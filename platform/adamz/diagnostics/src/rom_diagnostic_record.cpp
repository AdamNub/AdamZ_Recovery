#include "adamz/diagnostics/rom_diagnostic_record.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

namespace adamz::diagnostics {
namespace {
constexpr std::uint8_t kMagic[] = {'A', 'Z', 'D', 'R'};
constexpr std::size_t kFixedHeaderBytes = 4 + 2 + 2 + 8 + 8 + 8 + 2 + 2 + 2 + 2 + 2 + 4;
constexpr std::size_t kChecksumBytes = 4;

void Put16(std::vector<std::uint8_t>* out, std::uint16_t v) {
    out->push_back(static_cast<std::uint8_t>(v));
    out->push_back(static_cast<std::uint8_t>(v >> 8));
}
void Put32(std::vector<std::uint8_t>* out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) out->push_back(static_cast<std::uint8_t>(v >> (i * 8)));
}
void Put64(std::vector<std::uint8_t>* out, std::uint64_t v) {
    for (unsigned i = 0; i < 8; ++i) out->push_back(static_cast<std::uint8_t>(v >> (i * 8)));
}
bool Get16(const std::uint8_t* p, std::size_t n, std::size_t* off, std::uint16_t* v) {
    if (*off > n || n - *off < 2) return false;
    *v = static_cast<std::uint16_t>(p[*off]) |
         static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[*off + 1]) << 8);
    *off += 2; return true;
}
bool Get32(const std::uint8_t* p, std::size_t n, std::size_t* off, std::uint32_t* v) {
    if (*off > n || n - *off < 4) return false;
    *v = 0;
    for (unsigned i = 0; i < 4; ++i) *v |= static_cast<std::uint32_t>(p[*off + i]) << (i * 8);
    *off += 4; return true;
}
bool Get64(const std::uint8_t* p, std::size_t n, std::size_t* off, std::uint64_t* v) {
    if (*off > n || n - *off < 8) return false;
    *v = 0;
    for (unsigned i = 0; i < 8; ++i) *v |= static_cast<std::uint64_t>(p[*off + i]) << (i * 8);
    *off += 8; return true;
}
std::uint32_t Crc32(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xffffffffU;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}
bool SafeIdentifier(const std::string& s, std::size_t max) {
    if (s.empty() || s.size() > max) return false;
    for (unsigned char c : s) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) return false;
    }
    return s != "." && s != "..";
}
bool SafeText(const std::string& s, std::size_t max) {
    if (s.empty() || s.size() > max) return false;
    for (unsigned char c : s) if (c < 0x20 || c == 0x7f) return false;
    return true;
}
bool ValidType(RomDiagnosticRecordType type) {
    const auto v = static_cast<std::uint16_t>(type);
    return v >= 1 && v <= 8;
}
bool Validate(const RomDiagnosticRecord& r) {
    return r.schema_version == 1 && ValidType(r.type) &&
           SafeIdentifier(r.record_id, 64) &&
           SafeIdentifier(r.rom_install_id, 64) &&
           SafeIdentifier(r.boot_session_id, 96) &&
           SafeText(r.rom_fingerprint, 256) &&
           SafeIdentifier(r.source, 64) &&
           r.sequence > 0 && r.payload.size() <= RomDiagnosticRecordCodec::kMaxPayloadBytes;
}
void PutString(std::vector<std::uint8_t>* out, const std::string& s) {
    Put16(out, static_cast<std::uint16_t>(s.size()));
    out->insert(out->end(), s.begin(), s.end());
}
bool GetString(const std::uint8_t* p, std::size_t n, std::size_t* off,
               std::size_t max, bool identifier, std::string* out) {
    std::uint16_t len = 0;
    if (!Get16(p, n, off, &len) || len == 0 || len > max || *off > n || n - *off < len) return false;
    out->assign(reinterpret_cast<const char*>(p + *off), len);
    *off += len;
    return identifier ? SafeIdentifier(*out, max) : SafeText(*out, max);
}
}  // namespace

bool RomDiagnosticRecordCodec::Encode(const RomDiagnosticRecord& record,
                                      std::vector<std::uint8_t>* encoded) {
    if (encoded == nullptr) return false;
    encoded->clear();
    if (!Validate(record)) return false;
    std::vector<std::uint8_t> out;
    out.reserve(kFixedHeaderBytes + record.record_id.size() + record.rom_install_id.size() +
                record.rom_fingerprint.size() + record.boot_session_id.size() +
                record.source.size() + record.payload.size() + kChecksumBytes);
    out.insert(out.end(), kMagic, kMagic + sizeof(kMagic));
    Put16(&out, record.schema_version);
    Put16(&out, static_cast<std::uint16_t>(record.type));
    Put64(&out, record.timestamp_unix_ms);
    Put64(&out, record.monotonic_elapsed_ms);
    Put64(&out, record.sequence);
    PutString(&out, record.record_id);
    PutString(&out, record.rom_install_id);
    PutString(&out, record.rom_fingerprint);
    PutString(&out, record.boot_session_id);
    PutString(&out, record.source);
    Put32(&out, static_cast<std::uint32_t>(record.payload.size()));
    out.insert(out.end(), record.payload.begin(), record.payload.end());
    if (out.size() + kChecksumBytes > kMaxEncodedBytes) return false;
    Put32(&out, Crc32(out.data(), out.size()));
    *encoded = std::move(out);
    return true;
}

bool RomDiagnosticRecordCodec::Decode(const std::uint8_t* data, std::size_t size,
                                      RomDiagnosticRecord* record) {
    if (record == nullptr) return false;
    *record = RomDiagnosticRecord{};
    if (data == nullptr || size < kFixedHeaderBytes + kChecksumBytes ||
        size > kMaxEncodedBytes || std::memcmp(data, kMagic, sizeof(kMagic)) != 0) return false;
    std::size_t off = sizeof(kMagic);
    RomDiagnosticRecord parsed;
    std::uint16_t type = 0;
    if (!Get16(data, size, &off, &parsed.schema_version) ||
        !Get16(data, size, &off, &type) ||
        !Get64(data, size, &off, &parsed.timestamp_unix_ms) ||
        !Get64(data, size, &off, &parsed.monotonic_elapsed_ms) ||
        !Get64(data, size, &off, &parsed.sequence)) return false;
    parsed.type = static_cast<RomDiagnosticRecordType>(type);
    if (!GetString(data, size, &off, 64, true, &parsed.record_id) ||
        !GetString(data, size, &off, 64, true, &parsed.rom_install_id) ||
        !GetString(data, size, &off, 256, false, &parsed.rom_fingerprint) ||
        !GetString(data, size, &off, 96, true, &parsed.boot_session_id) ||
        !GetString(data, size, &off, 64, true, &parsed.source)) return false;
    std::uint32_t payload_size = 0;
    if (!Get32(data, size, &off, &payload_size) ||
        payload_size > kMaxPayloadBytes || off > size ||
        size - off != static_cast<std::size_t>(payload_size) + kChecksumBytes) return false;
    parsed.payload.assign(data + off, data + off + payload_size);
    off += payload_size;
    std::uint32_t stored_crc = 0;
    if (!Get32(data, size, &off, &stored_crc) || off != size ||
        stored_crc != Crc32(data, size - kChecksumBytes) || !Validate(parsed)) return false;
    *record = std::move(parsed);
    return true;
}

}  // namespace adamz::diagnostics
