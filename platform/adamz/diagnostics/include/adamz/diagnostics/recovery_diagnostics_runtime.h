#pragma once
#include "adamz/diagnostics/recovery_diagnostics_startup.h"
#include "adamz/diagnostics/recovery_diagnostics_lifecycle.h"
#include "adamz/diagnostics/posix_rom_diagnostic_importer.h"
#include "adamz/diagnostics/posix_rom_diagnostic_archive_sink.h"
#include "adamz/diagnostics/posix_diagnostics_retention_manager.h"
#include <memory>
namespace adamz::diagnostics {
class RecoveryDiagnosticsRuntime final {
public:
    RecoveryDiagnosticsRuntime(std::string persistent_directory,
                               std::string pstore_directory,
                               const IBootDiagnosticsClock& clock,
                               std::string boot_session_id,
                               std::string rom_spool_directory = {},
                               uid_t rom_spool_owner_uid = 0);
    ~RecoveryDiagnosticsRuntime();
    RecoveryDiagnosticsRuntime(const RecoveryDiagnosticsRuntime&) = delete;
    RecoveryDiagnosticsRuntime& operator=(const RecoveryDiagnosticsRuntime&) = delete;
    bool RegisterTwrpStartupHook();
    void UnregisterTwrpStartupHook();
    const RecoveryDiagnosticsStartupReport& report() const { return report_; }
    bool started() const { return started_; }
private:
    static int StartThunk(void* context);
    int Start();
    PosixBootDiagnosticsStore store_;
    BootDiagnosticsRecorder recorder_;
    PosixPstoreCollector pstore_collector_;
    RecoveryDiagnosticsStartup startup_;
    std::unique_ptr<PosixRomDiagnosticArchiveSink> rom_sink_;
    std::unique_ptr<PosixRomDiagnosticImporter> rom_importer_;
    RecoveryDiagnosticsStartupReport report_;
    const IBootDiagnosticsClock& clock_;
    std::string persistent_directory_;
    std::string rom_spool_directory_;
    uid_t rom_spool_owner_uid_{0};
    bool registered_{false};
    bool started_{false};
};
}  // namespace adamz::diagnostics
