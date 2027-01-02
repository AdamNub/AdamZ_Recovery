#include "adamz/diagnostics/diagnostic_log_export.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <regex>
namespace adamz::diagnostics {
namespace {
std::string Lower(const std::string& value) {
    std::string lower(value);
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower;
}
bool SensitiveKey(const std::string& key) {
    const std::string lower = Lower(key);
    static const char* keys[] = {"password","passwd","token","secret","authorization",
        "cookie","private_key","privatekey","api_key","apikey","access_key",
        "accesskey","refresh_token","client_secret"};
    for (const char* candidate : keys) if (lower == candidate) return true;
    return false;
}
std::string Redact(const std::string& in) {
    std::string out;
    std::size_t pos = 0;
    while (pos < in.size()) {
        const std::size_t sep = in.find_first_of("=:", pos);
        if (sep == std::string::npos) { out.append(in, pos, std::string::npos); break; }
        std::size_t start = sep;
        while (start > pos) {
            const unsigned char c = static_cast<unsigned char>(in[start - 1]);
            if (!(std::isalnum(c) || c == '_' || c == '-')) break;
            --start;
        }
        const std::string key = in.substr(start, sep - start);
        if (!SensitiveKey(key)) { out.append(in, pos, sep - pos + 1); pos = sep + 1; continue; }
        out.append(in, pos, start - pos);
        out.append(key);
        out.push_back(in[sep]);
        std::size_t value = sep + 1;
        while (value < in.size() && std::isspace(static_cast<unsigned char>(in[value])))
            out.push_back(in[value++]);
        out.append("[REDACTED]");
        pos = value;
        std::size_t value_end = pos;
        while (value_end < in.size() &&
               !std::isspace(static_cast<unsigned char>(in[value_end])) &&
               in[value_end] != ',' && in[value_end] != ';') ++value_end;
        if (Lower(key) == "authorization") {
            const std::string scheme = Lower(in.substr(pos, value_end - pos));
            if (scheme == "bearer" || scheme == "basic") {
                pos = value_end;
                while (pos < in.size() && std::isspace(static_cast<unsigned char>(in[pos])))
                    ++pos;
                while (pos < in.size() && !std::isspace(static_cast<unsigned char>(in[pos])) &&
                       in[pos] != ',' && in[pos] != ';') ++pos;
            } else pos = value_end;
        } else pos = value_end;
    }
    return out;
}
std::string Quote(const std::string& raw, bool redact) {
    const std::string value = redact ? Redact(raw) : raw;
    std::string out = "\"";
    for (unsigned char c : value) {
        switch (c) {
            case '"': out.push_back('\\'); out.push_back('"'); break;
            case '\\': out.push_back('\\'); out.push_back('\\'); break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char escaped[7];
                    std::snprintf(escaped, sizeof(escaped), "\\u%04x", c);
                    out += escaped;
                } else out.push_back(static_cast<char>(c));
        }
    }
    out.push_back('"');
    return out;
}
const char* Severity(DiagnosticSeverity s) {
    switch (s) {
        case DiagnosticSeverity::kInfo: return "info";
        case DiagnosticSeverity::kWarning: return "warning";
        case DiagnosticSeverity::kError: return "error";
        case DiagnosticSeverity::kCritical: return "critical";
    }
    return "unknown";
}
const char* Source(DiagnosticSource s) {
    switch (s) {
        case DiagnosticSource::kRecoveryStartup: return "recovery_startup";
        case DiagnosticSource::kKernel: return "kernel";
        case DiagnosticSource::kPstore: return "pstore";
        case DiagnosticSource::kInit: return "init";
        case DiagnosticSource::kMount: return "mount";
        case DiagnosticSource::kBackup: return "backup";
        case DiagnosticSource::kRestore: return "restore";
        case DiagnosticSource::kInstall: return "install";
        case DiagnosticSource::kDevice: return "device";
        case DiagnosticSource::kWatchdog: return "watchdog";
        case DiagnosticSource::kOther: return "other";
    }
    return "unknown";
}
const char* RomType(RomDiagnosticRecordType type) {
    switch (type) {
        case RomDiagnosticRecordType::kBootStart: return "boot_start";
        case RomDiagnosticRecordType::kBootComplete: return "boot_complete";
        case RomDiagnosticRecordType::kBootFailure: return "boot_failure";
        case RomDiagnosticRecordType::kLogSnapshot: return "log_snapshot";
        case RomDiagnosticRecordType::kTombstone: return "tombstone";
        case RomDiagnosticRecordType::kServiceFailure: return "service_failure";
        case RomDiagnosticRecordType::kPstoreReference: return "pstore_reference";
        case RomDiagnosticRecordType::kAgentStatus: return "agent_status";
    }
    return "unknown";
}
std::string Encode(const BootDiagnosticEvent& e, bool redact) {
    return "{\"sequence\":" + std::to_string(e.sequence) +
        ",\"timestamp_unix_seconds\":" + std::to_string(e.timestamp_unix_seconds) +
        ",\"boot_session_id\":" + Quote(e.boot_session_id, redact) +
        ",\"severity\":" + Quote(Severity(e.severity), false) +
        ",\"source\":" + Quote(Source(e.source), false) +
        ",\"code\":" + Quote(e.code, redact) +
        ",\"summary\":" + Quote(e.summary, redact) + "}";
}
std::string EncodeRomMetadata(const RomDiagnosticRecord& r) {
    return "{\"record_id\":" + Quote(r.record_id, false) +
        ",\"timestamp_unix_ms\":" + std::to_string(r.timestamp_unix_ms) +
        ",\"boot_session_id\":" + Quote(r.boot_session_id, false) +
        ",\"sequence\":" + std::to_string(r.sequence) +
        ",\"type\":" + Quote(RomType(r.type), false) +
        ",\"source\":" + Quote(r.source, false) +
        ",\"payload_bytes\":" + std::to_string(r.payload.size()) +
        ",\"payload_included\":false}";
}
template <typename T, typename Encoder>
bool ExportArray(const std::vector<T>& records, const DiagnosticExportOptions& options,
                 std::string* output, Encoder encode) {
    if (output == nullptr) return false;
    output->clear();
    if (options.max_bytes < 2 || options.max_events == 0) return false;
    output->push_back('[');
    const std::size_t count = std::min(records.size(), options.max_events);
    std::size_t written = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::string item = encode(records[i]);
        const std::size_t separator = written == 0 ? 0 : 1;
        if (output->size() + separator + item.size() + 1 > options.max_bytes) break;
        if (separator) output->push_back(',');
        output->append(item);
        ++written;
    }
    output->push_back(']');
    return true;
}
}  // namespace

std::string RedactDiagnosticText(const std::string& value) {
    return Redact(value);
}

bool RedactRomDiagnosticPayload(const std::vector<std::uint8_t>& payload,
                                std::size_t max_output_bytes, std::string* output) {
    if (output == nullptr) return false;
    output->clear();
    if (max_output_bytes == 0 || payload.size() > 256U * 1024U) return false;
    std::string value;
    value.reserve(payload.size());
    for (std::uint8_t c : payload) {
        if (c == '\n' || c == '\r' || c == '\t' || (c >= 0x20 && c != 0x7f))
            value.push_back(static_cast<char>(c));
        else value.push_back(' ');
    }
    static const std::regex authorization_scheme(
        R"((authorization\s*[=:]\s*(?:bearer|basic)\s+)[^\s,;\r\n]+)",
        std::regex::icase);
    value = std::regex_replace(value, authorization_scheme, "$1[REDACTED]");
    static const std::regex credentials(
        R"((password|passwd|token|secret|authorization|cookie|api[_-]?key|access[_-]?key|refresh[_-]?token|client[_-]?secret|private[_-]?key)\s*([=:])\s*("[^"\r\n]*"|'[^'\r\n]*'|[^\s,;\r\n]+))",
        std::regex::icase);
    value = std::regex_replace(value, credentials, "$1$2[REDACTED]");
    static const std::regex identity(
        R"((imei|imsi|serial(?:_number)?|android_id|device_id|subscriber_id|phone(?:_number)?)\s*([=:])\s*[^\s,;\r\n]+)",
        std::regex::icase);
    value = std::regex_replace(value, identity, "$1$2[REDACTED]");
    static const std::regex email(R"([A-Z0-9._%+-]+@[A-Z0-9.-]+\.[A-Z]{2,})", std::regex::icase);
    value = std::regex_replace(value, email, "[EMAIL]");
    static const std::regex mac(R"((?:[0-9A-F]{2}:){5}[0-9A-F]{2})", std::regex::icase);
    value = std::regex_replace(value, mac, "[MAC]");
    static const std::regex ipv4(R"((?:[0-9]{1,3}\.){3}[0-9]{1,3})");
    value = std::regex_replace(value, ipv4, "[IP]");
    static const std::regex long_number(R"([0-9]{14,16})");
    value = std::regex_replace(value, long_number, "[LONG_NUMBER]");
    static const std::regex phone(R"([+]?[0-9][0-9 ()-]{7,}[0-9])");
    value = std::regex_replace(value, phone, "[PHONE]");
    if (value.size() > max_output_bytes) return false;
    *output = value;
    return true;
}

bool ExportDiagnosticEventsJson(const std::vector<BootDiagnosticEvent>& events,
        const DiagnosticExportOptions& options, std::string* output) {
    return ExportArray(events, options, output, [&](const BootDiagnosticEvent& event) {
        return Encode(event, options.redact_sensitive_values);
    });
}
bool ExportRomDiagnosticMetadataJson(
        const std::vector<RomDiagnosticRecord>& records,
        const DiagnosticExportOptions& options, std::string* output) {
    return ExportArray(records, options, output, EncodeRomMetadata);
}
}  // namespace adamz::diagnostics
