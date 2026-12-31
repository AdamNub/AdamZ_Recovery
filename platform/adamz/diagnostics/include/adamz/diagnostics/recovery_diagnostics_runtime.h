#pragma once

#include "adamz/diagnostics/recovery_diagnostics_startup.h"
#include "adamz/diagnostics/recovery_diagnostics_lifecycle.h"

namespace adamz::diagnostics {

// Production composition root for recovery startup. The device adapter passes
// paths selected by its verified profile and a clock implementation. This
// class makes no device, partition, or mount-point assumptions.
class RecoveryDiagnosticsRuntime final {
public:
    RecoveryDiagnosticsRuntime(std::string persistent_directory,
                               std::string pstore_directory,
                               const IBootDiagnosticsClock& clock,
                               std::string boot_session_id);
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
    RecoveryDiagnosticsStartupReport report_;
    const IBootDiagnosticsClock& clock_;
    bool registered_{false};
    bool started_{false};
};

}  // namespace adamz::diagnostics
