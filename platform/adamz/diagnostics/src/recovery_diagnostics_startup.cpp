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

    // Import previous-boot Android records before pstore capture competes for
    // the shared archive budget. The importer only deletes after durable sink
    // acknowledgement; failures never block recovery startup.
    if (rom_importer_ != nullptr) {
        report.rom_import_attempted = true;
        RomDiagnosticImportResult imported;
        report.rom_import_succeeded = rom_importer_->ImportAvailable(&imported);
        report.rom_records_imported = imported.imported;
        report.rom_records_remaining = imported.remaining;
        (void)recorder_.Record(
            report.rom_import_succeeded ? DiagnosticSeverity::kInfo
                                        : DiagnosticSeverity::kWarning,
            DiagnosticSource::kRecoveryStartup,
            report.rom_import_succeeded ? "rom_diagnostics.import"
                                        : "rom_diagnostics.import_failed",
            report.rom_import_succeeded
                ? "Previous Android ROM diagnostics import pass completed"
                : "ROM diagnostics import failed; uncommitted source records were retained");
    }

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
    return {};
}
}  // namespace adamz::diagnostics
