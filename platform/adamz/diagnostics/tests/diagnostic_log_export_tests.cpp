#include "adamz/diagnostics/diagnostic_log_export.h"
#include <cassert>
#include <string>
using namespace adamz::diagnostics;
int main() {
    BootDiagnosticEvent e;
    e.sequence=7; e.timestamp_unix_seconds=1700000000; e.boot_session_id="boot-7";
    e.severity=DiagnosticSeverity::kError; e.source=DiagnosticSource::kKernel;
    e.code="AUTH_FAILURE";
    e.summary="password=hunter2 token: abc123; Authorization: Bearer bearer-secret mount failed \"disk\"\nretry";
    std::string out="stale";
    DiagnosticExportOptions options;
    assert(ExportDiagnosticEventsJson({e}, options, &out));
    assert(out.front()=='[' && out.back()==']');
    assert(out.find("hunter2")==std::string::npos && out.find("abc123")==std::string::npos);
    assert(out.find("bearer-secret")==std::string::npos);
    assert(out.find("password=[REDACTED]")!=std::string::npos);
    assert(out.find("token: [REDACTED]")!=std::string::npos);
    assert(out.find("\\\"disk\\\"")!=std::string::npos && out.find("\\nretry")!=std::string::npos);
    options.redact_sensitive_values=false;
    assert(ExportDiagnosticEventsJson({e}, options, &out) && out.find("hunter2")!=std::string::npos);
    options={}; options.max_events=1;
    BootDiagnosticEvent second=e; second.sequence=8;
    assert(ExportDiagnosticEventsJson({e,second}, options, &out));
    assert(out.find("\"sequence\":7")!=std::string::npos && out.find("\"sequence\":8")==std::string::npos);
    options={}; options.max_bytes=8;
    assert(ExportDiagnosticEventsJson({e}, options, &out) && out=="[]");
    options.max_bytes=1;
    assert(!ExportDiagnosticEventsJson({e}, options, &out) && out.empty());
    assert(!ExportDiagnosticEventsJson({e}, options, nullptr));

    std::string raw = "token=topsecret imei=1234567890123456 serial_number=ABC123 "
        "user@example.com AA:BB:CC:DD:EE:FF 192.168.1.22 ordinary failure";
    std::vector<std::uint8_t> payload(raw.begin(), raw.end());
    std::string safe;
    assert(RedactRomDiagnosticPayload(payload, 4096, &safe));
    assert(safe.find("topsecret") == std::string::npos);
    assert(safe.find("1234567890123456") == std::string::npos);
    assert(safe.find("ABC123") == std::string::npos);
    assert(safe.find("user@example.com") == std::string::npos);
    assert(safe.find("AA:BB:CC:DD:EE:FF") == std::string::npos);
    assert(safe.find("192.168.1.22") == std::string::npos);
    assert(safe.find("ordinary failure") != std::string::npos);

    const std::string extended =
        "password=\"two words\" api_key:XYZ-SECRET "
        "Authorization: Bearer BEARER-SECRET "
        "Authorization=Basic BASIC-SECRET "
        "phone_number=+1-202-555-0199 keep=mount-failed";
    payload.assign(extended.begin(), extended.end());
    assert(RedactRomDiagnosticPayload(payload, 4096, &safe));
    assert(safe.find("two words") == std::string::npos);
    assert(safe.find("XYZ-SECRET") == std::string::npos);
    assert(safe.find("BEARER-SECRET") == std::string::npos);
    assert(safe.find("BASIC-SECRET") == std::string::npos);
    assert(safe.find("+1-202-555-0199") == std::string::npos);
    assert(safe.find("mount-failed") != std::string::npos);

    payload = {static_cast<std::uint8_t>('a'), 0x01,
               static_cast<std::uint8_t>('b'), 0x7f};
    assert(RedactRomDiagnosticPayload(payload, 4096, &safe));
    assert(safe == "a b ");
    assert(!RedactRomDiagnosticPayload(payload, 1, &safe) && safe.empty());
    return 0;
}
