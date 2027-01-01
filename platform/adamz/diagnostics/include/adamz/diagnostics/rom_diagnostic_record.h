#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace adamz::diagnostics {

// Versioned, device-independent wire record shared by the installed-ROM
// producer and recovery importer. Payloads are bounded opaque bytes; callers
// must apply source allowlists and privacy filtering before constructing them.
enum class RomDiagnosticRecordType : std::uint16_t {
    kBootStart = 1,
    kBootComplete = 2,
    kBootFailure = 3,
    kLogSnapshot = 4,
    kTombstone = 5,
    kServiceFailure = 6,
    kPstoreReference = 7,
    kAgentStatus = 8,
};

struct RomDiagnosticRecord {
    std::uint16_t schema_version{1};
    RomDiagnosticRecordType type{RomDiagnosticRecordType::kAgentStatus};
    std::string record_id;
    std::uint64_t timestamp_unix_ms{0};  // zero means wall clock unavailable
    std::uint64_t monotonic_elapsed_ms{0};
    std::string rom_install_id;
    std::string rom_fingerprint;
    std::string boot_session_id;
    std::uint64_t sequence{0};
    std::string source;
    std::vector<std::uint8_t> payload;
};

// AZDR v1 is a length-delimited binary envelope with CRC-32 for accidental
// corruption detection (not authentication). All integers are little-endian.
// Decode rejects unknown versions/types, invalid identifiers, oversized
// fields, inconsistent lengths and checksum failures before returning data.
class RomDiagnosticRecordCodec final {
public:
    static constexpr std::size_t kMaxPayloadBytes = 256U * 1024U;
    static constexpr std::size_t kMaxEncodedBytes = 264U * 1024U;

    static bool Encode(const RomDiagnosticRecord& record,
                       std::vector<std::uint8_t>* encoded);
    static bool Decode(const std::uint8_t* data, std::size_t size,
                       RomDiagnosticRecord* record);
};

}  // namespace adamz::diagnostics
