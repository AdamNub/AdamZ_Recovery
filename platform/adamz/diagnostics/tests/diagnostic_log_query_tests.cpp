#include "adamz/diagnostics/diagnostic_log_query.h"

#include <cassert>
#include <vector>

using namespace adamz::diagnostics;

namespace {
BootDiagnosticEvent Event(std::uint64_t sequence, std::uint64_t timestamp,
                           DiagnosticSeverity severity, DiagnosticSource source,
                           const char* session, const char* code, const char* summary) {
    BootDiagnosticEvent event;
    event.sequence = sequence;
    event.timestamp_unix_seconds = timestamp;
    event.severity = severity;
    event.source = source;
    event.boot_session_id = session;
    event.code = code;
    event.summary = summary;
    return event;
}
}  // namespace

int main() {
    const std::vector<BootDiagnosticEvent> events = {
        Event(1, 100, DiagnosticSeverity::kInfo, DiagnosticSource::kRecoveryStartup,
              "boot-a", "RECOVERY_START", "Recovery startup complete"),
        Event(2, 110, DiagnosticSeverity::kError, DiagnosticSource::kKernel,
              "boot-a", "KERNEL_PANIC", "Previous kernel panic captured"),
        Event(3, 120, DiagnosticSeverity::kWarning, DiagnosticSource::kMount,
              "boot-b", "MOUNT_RETRY", "Data mount retry"),
        Event(4, 130, DiagnosticSeverity::kCritical, DiagnosticSource::kWatchdog,
              "boot-b", "WATCHDOG_RESET", "Watchdog reset detected"),
    };

    DiagnosticLogQuery query;
    query.filter_severity = true;
    query.severity = DiagnosticSeverity::kError;
    auto result = FilterDiagnosticEvents(events, query);
    assert(result.size() == 1 && result[0].sequence == 2);

    query = {};
    query.filter_source = true;
    query.source = DiagnosticSource::kMount;
    result = FilterDiagnosticEvents(events, query);
    assert(result.size() == 1 && result[0].sequence == 3);

    query = {};
    query.boot_session_id = "boot-b";
    result = FilterDiagnosticEvents(events, query);
    assert(result.size() == 2 && result.front().sequence == 3);

    query = {};
    query.after_timestamp_unix_seconds = 110;
    query.before_timestamp_unix_seconds = 120;
    result = FilterDiagnosticEvents(events, query);
    assert(result.size() == 2 && result[0].sequence == 2 &&
           result[1].sequence == 3);

    query = {};
    query.text = "KeRnEl PaNiC";
    result = FilterDiagnosticEvents(events, query);
    assert(result.size() == 1 && result[0].sequence == 2);

    query = {};
    query.text = "BOOT-B";
    result = FilterDiagnosticEvents(events, query);
    assert(result.size() == 2);

    query = {};
    query.filter_severity = true;
    query.severity = DiagnosticSeverity::kCritical;
    query.filter_source = true;
    query.source = DiagnosticSource::kWatchdog;
    query.text = "reset";
    query.limit = 1;
    result = FilterDiagnosticEvents(events, query);
    assert(result.size() == 1 && result[0].sequence == 4);

    query = {};
    query.filter_min_severity = true;
    query.min_severity = DiagnosticSeverity::kError;
    result = FilterDiagnosticEvents(events, query);
    assert(result.size() == 2 && result[0].sequence == 2 &&
           result[1].sequence == 4);

    query.limit = 0;
    query.text = "not-present";
    assert(FilterDiagnosticEvents(events, query).empty());
    return 0;
}
