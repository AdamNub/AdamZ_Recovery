#include "adamz/diagnostics/recovery_diagnostics_lifecycle.h"
#include <mutex>
namespace {
std::mutex g_mutex;
void* g_context = nullptr;
AdamzDiagnosticsRecoveryStartupCallback g_callback = nullptr;
bool g_dispatched = false;
}
extern "C" int adamz_diagnostics_register_recovery_startup(void* context, AdamzDiagnosticsRecoveryStartupCallback callback) {
    if (context == nullptr || callback == nullptr) return 0;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_callback != nullptr || g_dispatched) return 0;
    g_context = context; g_callback = callback; return 1;
}
extern "C" void adamz_diagnostics_unregister_recovery_startup(void* context) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_context == context && !g_dispatched) { g_context = nullptr; g_callback = nullptr; }
}
extern "C" int adamz_diagnostics_notify_recovery_startup(void) {
    void* context = nullptr;
    AdamzDiagnosticsRecoveryStartupCallback callback = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_dispatched) return ADAMZ_DIAGNOSTICS_LIFECYCLE_NOT_HANDLED;
        if (g_callback == nullptr) return ADAMZ_DIAGNOSTICS_LIFECYCLE_NOT_HANDLED;
        g_dispatched = true; context = g_context; callback = g_callback;
        g_context = nullptr; g_callback = nullptr;
    }
    if (callback == nullptr) return ADAMZ_DIAGNOSTICS_LIFECYCLE_NOT_HANDLED;
    try {
        const int result = callback(context);
        if (result > 0) return ADAMZ_DIAGNOSTICS_LIFECYCLE_READY;
        if (result == 0) return ADAMZ_DIAGNOSTICS_LIFECYCLE_NOT_HANDLED;
        return ADAMZ_DIAGNOSTICS_LIFECYCLE_FAILED;
    } catch (...) { return ADAMZ_DIAGNOSTICS_LIFECYCLE_FAILED; }
}
