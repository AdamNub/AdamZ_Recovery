#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::core {

constexpr std::size_t kMaxManagedTasks = 128;

enum class TaskState {
    kQueued,
    kRunning,
    kCompleted,
    kFailed,
    kCancelled,
    kInterrupted,
};

struct ManagedTask {
    std::uint64_t task_id{0};
    std::string kind;
    std::string label;
    TaskState state{TaskState::kQueued};
    int progress_percent{-1};  // -1 = indeterminate, 0..100 when known.
    bool cancel_requested{false};
    std::string error_message;
    std::uint64_t created_at_unix_seconds{0};
    std::uint64_t updated_at_unix_seconds{0};
};

const char* TaskStateToString(TaskState state) noexcept;

// Thread-safe unified tracker for long-running recovery tasks.
// Enforces valid state transitions, cooperative cancellation, bounded history,
// and interruption recovery (marks queued/running tasks as kInterrupted).
class TaskManager final {
public:
    explicit TaskManager(std::size_t max_tasks = kMaxManagedTasks);

    Result<ManagedTask> Create(const std::string& kind,
                               const std::string& label,
                               std::uint64_t now_unix_seconds);

    Result<bool> Start(std::uint64_t task_id, std::uint64_t now_unix_seconds);
    Result<bool> ReportProgress(std::uint64_t task_id,
                                int progress_percent,
                                std::uint64_t now_unix_seconds);
    Result<bool> RequestCancel(std::uint64_t task_id, std::uint64_t now_unix_seconds);
    Result<bool> Complete(std::uint64_t task_id, std::uint64_t now_unix_seconds);
    Result<bool> Fail(std::uint64_t task_id,
                      const std::string& error_message,
                      std::uint64_t now_unix_seconds);
    Result<bool> MarkCancelled(std::uint64_t task_id, std::uint64_t now_unix_seconds);

    // Marks every queued/running task as kInterrupted after an unexpected restart.
    std::size_t RecoverInterrupted(std::uint64_t now_unix_seconds);

    std::optional<ManagedTask> Get(std::uint64_t task_id) const;
    std::vector<ManagedTask> List(std::optional<TaskState> filter = std::nullopt) const;
    bool HasActiveTasks() const;

private:
    ManagedTask* FindUnlocked(std::uint64_t task_id);

    std::size_t max_tasks_;
    mutable std::mutex mutex_;
    std::uint64_t next_id_{1};
    std::vector<ManagedTask> tasks_;
};

}  // namespace adamz::core
