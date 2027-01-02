#pragma once

#include "adamz/diagnostics/rom_diagnostic_record.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace adamz::diagnostics {

struct RomDiagnosticArchiveQuery {
    std::string rom_install_id;
    std::string boot_session_id;
    std::string rom_fingerprint;
    std::string source;
    std::string text;
    bool filter_type{false};
    RomDiagnosticRecordType type{RomDiagnosticRecordType::kBootStart};
    std::uint64_t after_timestamp_unix_ms{0};
    std::uint64_t before_timestamp_unix_ms{0};
    std::size_t limit{0};
};

// Reads imported AZDR records from an already-initialized recovery archive.
// The caller supplies only the trusted archive directory selected by recovery
// configuration. Reads are serialized with archive writers using the shared
// boot-diagnostics.lock and fail closed on malformed entries.
class PosixRomDiagnosticArchiveReader final {
public:
    static constexpr std::uint64_t kMaxArchiveBytes = 2ULL * 1024ULL * 1024ULL;
    static constexpr std::size_t kMaxRecords = 4096;

    explicit PosixRomDiagnosticArchiveReader(std::string archive_directory);
    bool Query(const RomDiagnosticArchiveQuery& query,
               std::vector<RomDiagnosticRecord>* records) const;

private:
    std::string archive_directory_;
};

}  // namespace adamz::diagnostics
