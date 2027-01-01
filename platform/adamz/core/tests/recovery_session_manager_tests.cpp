#include "adamz/core/recovery_session_manager.h"

#include <cstdlib>
#include <iostream>

using namespace adamz::core;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

}  // namespace

int main() {
    RecoverySessionManager manager;
    Check(!manager.IsActive(), "starts inactive");
    Check(!manager.BeginSession("../bad", 100).ok(), "unsafe session id rejected");
    Check(manager.BeginSession("boot-abc123", 100, true).ok(), "crash-recovered session begins");
    Check(manager.IsActive() && manager.Snapshot().previous_session_unclean &&
              manager.Snapshot().state == RecoverySessionState::kRecoveredFromCrash,
          "unclean previous session flagged");

    Check(!manager.BeginSession("boot-second", 101).ok(), "duplicate active session denied");

    auto op1 = manager.RecordOperation("op-1", "backup.create", "succeeded", 105);
    Check(op1.ok() && op1.value().sequence == 1, "operation recorded");

    Check(!manager.FinishCleanShutdown(120).ok(), "cannot finish shutdown before starting");
    Check(manager.BeginShutdown().ok(), "shutdown initiated");
    Check(!manager.RecordOperation("op-2", "wipe", "denied", 110).ok(),
          "operations blocked during shutdown");
    Check(!manager.FinishCleanShutdown(50).ok(), "backdated shutdown timestamp rejected");
    Check(manager.FinishCleanShutdown(120).ok(), "clean shutdown completed");
    Check(!manager.IsActive() && manager.Snapshot().state == RecoverySessionState::kCleanShutdown,
          "session marked clean shutdown");

    Check(manager.BeginSession("boot-next", 200, false).ok() &&
              manager.Snapshot().state == RecoverySessionState::kActive &&
              manager.Snapshot().operations.empty(),
          "fresh session begins cleanly after shutdown");

    std::cout << "All recovery session manager tests passed\n";
    return 0;
}
