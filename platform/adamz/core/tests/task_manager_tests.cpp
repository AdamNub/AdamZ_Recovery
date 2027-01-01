#include "adamz/core/task_manager.h"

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
    TaskManager manager(2);

    auto t1 = manager.Create("backup.create", "Create backup", 10);
    Check(t1.ok() && t1.value().state == TaskState::kQueued, "task 1 queued");
    Check(manager.HasActiveTasks(), "has active tasks");

    Check(!manager.Complete(t1.value().task_id, 11).ok(), "queued task cannot complete");
    Check(manager.Start(t1.value().task_id, 12).ok(), "task 1 started");
    Check(manager.ReportProgress(t1.value().task_id, 50, 13).ok(), "progress 50");
    Check(!manager.ReportProgress(t1.value().task_id, 25, 14).ok(), "regressing progress rejected");
    Check(manager.Complete(t1.value().task_id, 15).ok(), "task 1 completed");
    Check(manager.Get(t1.value().task_id)->progress_percent == 100, "completed sets 100%");

    auto t2 = manager.Create("package.verify", "Verify OTA", 16);
    Check(t2.ok(), "task 2 created");
    Check(manager.Start(t2.value().task_id, 17).ok(), "task 2 started");
    Check(manager.RequestCancel(t2.value().task_id, 18).ok() &&
              manager.Get(t2.value().task_id)->cancel_requested,
          "cancel requested");

    // Evicts finished t1 to make room for t3.
    auto t3 = manager.Create("storage.scan", "Scan storage", 19);
    Check(t3.ok() && !manager.Get(t1.value().task_id).has_value(),
          "finished task evicted at capacity");

    // Capacity full of active tasks denies new creation.
    Check(!manager.Create("extra.job", "Extra job", 20).ok(),
          "active-task cap enforced");

    // Interruption recovery marks all active tasks as interrupted.
    Check(manager.RecoverInterrupted(25) == 2, "two active tasks recovered as interrupted");
    Check(!manager.HasActiveTasks(), "no active tasks after recovery");
    Check(manager.List(TaskState::kInterrupted).size() == 2, "both tasks marked interrupted");

    std::cout << "All task manager tests passed\n";
    return 0;
}
