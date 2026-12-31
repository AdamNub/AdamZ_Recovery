#include "adamz/diagnostics/recovery_diagnostics_runtime.h"
#include "adamz/diagnostics/recovery_diagnostics_lifecycle.h"

namespace adamz::diagnostics {

RecoveryDiagnosticsRuntime::RecoveryDiagnosticsRuntime(
        std::string persistent_directory, std::string pstore_directory,
        const IBootDiagnosticsClock& clock, std::string boot_session_id)
    : store_(persistent_directory),
      recorder_(store_, clock),
      pstore_collector_(std::move(pstore_directory), std::move(persistent_directory)),
      startup_(store_, recorder_, pstore_collector_, std::move(boot_session_id)),
      clock_(clock) {}

RecoveryDiagnosticsRuntime::~RecoveryDiagnosticsRuntime() {
    UnregisterTwrpStartupHook();
}

bool RecoveryDiagnosticsRuntime::RegisterTwrpStartupHook() {
    if (registered_) return true;
    registered_ = adamz_diagnostics_register_recovery_startup(
        this, &RecoveryDiagnosticsRuntime::StartThunk) == 1;
    return registered_;
}

void RecoveryDiagnosticsRuntime::UnregisterTwrpStartupHook() {
    if (!registered_) return;
    adamz_diagnostics_unregister_recovery_startup(this);
    registered_ = false;
}

int RecoveryDiagnosticsRuntime::StartThunk(void* context) {
    if (context == nullptr) return ADAMZ_DIAGNOSTICS_LIFECYCLE_FAILED;
    return static_cast<RecoveryDiagnosticsRuntime*>(context)->Start();
}

int RecoveryDiagnosticsRuntime::Start() {
    if (started_) return report_.store_ready && report_.session_started
        ? ADAMZ_DIAGNOSTICS_LIFECYCLE_READY
        : ADAMZ_DIAGNOSTICS_LIFECYCLE_FAILED;
    // Start is called by TWRP only after the device runtime has confirmed that
    // its profile-selected persistent destination is mounted and available.
    report_ = startup_.Start(clock_.NowUnixSeconds());
    started_ = report_.store_ready && report_.session_started;
    return started_ ? ADAMZ_DIAGNOSTICS_LIFECYCLE_READY
                    : ADAMZ_DIAGNOSTICS_LIFECYCLE_FAILED;
}

}  // namespace adamz::diagnostics
