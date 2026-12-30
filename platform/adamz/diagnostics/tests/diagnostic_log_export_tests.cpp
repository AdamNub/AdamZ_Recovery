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
    assert(out.find("hunter2")==std::string::npos && out.find("abc123")==std::string::npos);\n    assert(out.find("bearer-secret")==std::string::npos);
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
    return 0;
}
