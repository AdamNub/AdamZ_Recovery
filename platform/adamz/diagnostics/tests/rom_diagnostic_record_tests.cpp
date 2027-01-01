#include "adamz/diagnostics/rom_diagnostic_record.h"

#include <cassert>
#include <cstdint>
#include <vector>

int main() {
    using namespace adamz::diagnostics;
    RomDiagnosticRecord input;
    input.type = RomDiagnosticRecordType::kBootStart;
    input.record_id = "rec-0001";
    input.timestamp_unix_ms = 1700000000000ULL;
    input.monotonic_elapsed_ms = 1250;
    input.rom_install_id = "install-abc";
    input.rom_fingerprint = "example/device:15/BUILD/123:userdebug";
    input.boot_session_id = "boot-0001";
    input.sequence = 1;
    input.source = "init";
    input.payload = {'b', 'o', 'o', 't'};

    std::vector<std::uint8_t> encoded;
    assert(RomDiagnosticRecordCodec::Encode(input, &encoded));
    RomDiagnosticRecord decoded;
    assert(RomDiagnosticRecordCodec::Decode(encoded.data(), encoded.size(), &decoded));
    assert(decoded.record_id == input.record_id);
    assert(decoded.rom_install_id == input.rom_install_id);
    assert(decoded.boot_session_id == input.boot_session_id);
    assert(decoded.timestamp_unix_ms == input.timestamp_unix_ms);
    assert(decoded.monotonic_elapsed_ms == input.monotonic_elapsed_ms);
    assert(decoded.sequence == input.sequence);
    assert(decoded.payload == input.payload);

    auto corrupt = encoded;
    corrupt[corrupt.size() / 2] ^= 0x40;
    assert(!RomDiagnosticRecordCodec::Decode(corrupt.data(), corrupt.size(), &decoded));

    assert(!RomDiagnosticRecordCodec::Decode(encoded.data(), encoded.size() - 1, &decoded));
    assert(!RomDiagnosticRecordCodec::Decode(nullptr, encoded.size(), &decoded));

    auto invalid = input;
    invalid.record_id = "../escape";
    assert(!RomDiagnosticRecordCodec::Encode(invalid, &encoded));
    invalid = input;
    invalid.sequence = 0;
    assert(!RomDiagnosticRecordCodec::Encode(invalid, &encoded));
    invalid = input;
    invalid.payload.assign(RomDiagnosticRecordCodec::kMaxPayloadBytes + 1, 0);
    assert(!RomDiagnosticRecordCodec::Encode(invalid, &encoded));

    // Unknown schema and record types fail closed even with a recomputed CRC.
    auto unknown_version = encoded;
    assert(RomDiagnosticRecordCodec::Encode(input, &unknown_version));
    unknown_version[4] = 2;
    const auto crc32 = [](const std::uint8_t* data, std::size_t size) {
        std::uint32_t crc = 0xffffffffU;
        for (std::size_t i = 0; i < size; ++i) {
            crc ^= data[i];
            for (unsigned bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
        }
        return ~crc;
    };
    const auto checksum = crc32(unknown_version.data(), unknown_version.size() - 4);
    for (unsigned i = 0; i < 4; ++i)
        unknown_version[unknown_version.size() - 4 + i] =
            static_cast<std::uint8_t>(checksum >> (i * 8));
    assert(!RomDiagnosticRecordCodec::Decode(unknown_version.data(), unknown_version.size(), &decoded));

    return 0;
}
