#pragma once
#ifdef __cplusplus
extern "C" {
#endif
#define ADAMZ_DIAGNOSTICS_LIFECYCLE_ABI 1u
enum {
    ADAMZ_DIAGNOSTICS_LIFECYCLE_NOT_HANDLED = 0,
    ADAMZ_DIAGNOSTICS_LIFECYCLE_READY = 1,
    ADAMZ_DIAGNOSTICS_LIFECYCLE_FAILED = -1,
};
typedef int (*AdamzDiagnosticsRecoveryStartupCallback)(void* context);
// Device runtime owns all providers and paths. This universal bridge owns none.
// One callback may register and it is dispatched at most once.
int adamz_diagnostics_register_recovery_startup(void* context, AdamzDiagnosticsRecoveryStartupCallback callback);
void adamz_diagnostics_unregister_recovery_startup(void* context);
int adamz_diagnostics_notify_recovery_startup(void);
#ifdef __cplusplus
}
#endif
