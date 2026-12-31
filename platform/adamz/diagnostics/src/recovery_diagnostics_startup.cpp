#include "adamz/diagnostics/recovery_diagnostics_startup.h"

#include <cstdio>

namespace adamz::diagnostics {

RecoveryDiagnosticsStartupReport RecoveryDiagnosticsStartup::Start(
        std::uint64_t timestamp_unix_seconds) try {
    RecoveryDiagnosticsStartupReport report;
    if (timestamp_unix_seconds == 0 || boot_session_id_.empty()) return report;

    report.store_ready = store_.Initialize();
    if (!report.store_ready) return report;

    report.session_started = recorder_.BeginSession(boot_session_id_);
    if (!report.session_started) return report;

    report.startup_event_recorded = recorder_.Record(
        DiagnosticSeverity::kInfo, DiagnosticSource::kRecoveryStartup,
        "recovery.startup", "Recovery diagnostics session started");

    report.pstore = pstore_collector_.Capture(timestamp_unix_seconds);
    char summary[256]{};
    const int length = std::snprintf(summary, sizeof(summary),
        "pstore source=%u destination=%u seen=%zu preserved=%zu skipped=%zu truncated=%zu bytes=%llu",
        report.pstore.source_available ? 1U : 0U,
        report.pstore.destination_available ? 1U : 0U,
        report.pstore.files_seen, report.pstore.files_preserved,
        report.pstore.files_skipped, report.pstore.files_truncated,
        static_cast<unsigned long long>(report.pstore.bytes_preserved));
    if (length > 0 && static_cast<std::size_t>(length) < sizeof(summary)) {
        (void)recorder_.Record(
            report.pstore.files_skipped > 0 ? DiagnosticSeverity::kWarning
                                            : DiagnosticSeverity::kInfo,
            DiagnosticSource::kPstore, "pstore.capture", summary);
    }
    return report;
} catch (...) {
    // Diagnostics are best-effort and must never prevent recovery startup.
    return {};
}

}  // namespace adamz::diagnostics
