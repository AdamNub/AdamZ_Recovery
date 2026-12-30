#include "adamz/diagnostics/recovery_diagnostics_lifecycle.h"
#include <cassert>
namespace {
int calls = 0;
int Startup(void* context) { assert(context == &calls); ++calls; return 1; }
}
int main() {
    assert(adamz_diagnostics_notify_recovery_startup() == ADAMZ_DIAGNOSTICS_LIFECYCLE_NOT_HANDLED);
    assert(adamz_diagnostics_register_recovery_startup(nullptr, Startup) == 0);
    assert(adamz_diagnostics_register_recovery_startup(&calls, nullptr) == 0);
    assert(adamz_diagnostics_register_recovery_startup(&calls, Startup) == 1);
    assert(adamz_diagnostics_register_recovery_startup(&calls, Startup) == 0);
    assert(adamz_diagnostics_notify_recovery_startup() == ADAMZ_DIAGNOSTICS_LIFECYCLE_READY);
    assert(calls == 1);
    assert(adamz_diagnostics_notify_recovery_startup() == ADAMZ_DIAGNOSTICS_LIFECYCLE_NOT_HANDLED);
    assert(calls == 1);
    assert(adamz_diagnostics_register_recovery_startup(&calls, Startup) == 0);
    return 0;
}
