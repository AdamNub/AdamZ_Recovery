#include "adamz/core/task_manager.h"

#include <algorithm>

namespace adamz::core {
namespace {

Error MakeError(ErrorCode code, const std::string& message) {
    return {code, message, "task-manager", false, false};
}

bool IsSafeKind(const std::string& kind) {
    if (kind.empty() || kind.size() > 48) return false;
    return std::all_of(kind.begin(), kind.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '.' || c == '_' || c == '-';
    });
}

bool IsPrintable(const std::string& text, std::size_t max_len) {
    if (text.size() > max_len) return false;
    return std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return c >= 0x20 && c <= 0x7e;
    });
}

bool IsActiveState(TaskState state) {
    return state == TaskState::kQueued || state == TaskState::kRunning;
}

}  // namespace

const char* TaskStateToString(TaskState state) noexcept {
    switch (state) {
        case TaskState::kQueued: return "queued";
        case TaskState::kRunning: return "running";
        case TaskState::kCompleted: return "completed";
        case TaskState::kFailed: return "failed";
        case TaskState::kCancelled: return "cancelled";
        case TaskState::kInterrupted: return "interrupted";
    }
    return "unknown";
}

TaskManager::TaskManager(std::size_t max_tasks)
    : max_tasks_(std::clamp<std::size_t>(max_tasks, 1, kMaxManagedTasks)) {}

ManagedTask* TaskManager::FindUnlocked(std::uint64_t task_id) {
    const auto it = std::find_if(tasks_.begin(), tasks_.end(),
                                 [task_id](const ManagedTask& t) { return t.task_id == task_id; });
    return it == tasks_.end() ? nullptr : &(*it);
}

Result<ManagedTask> TaskManager::Create(const std::string& kind,
                                        const std::string& label,
                                        std::uint64_t now_unix_seconds) {
    if (!IsSafeKind(kind) || label.empty() || !IsPrintable(label, 96)) {
        return Result<ManagedTask>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Task kind or label is invalid"));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (tasks_.size() >= max_tasks_) {
        // Evict the oldest finished task before rejecting.
        const auto done = std::find_if(tasks_.begin(), tasks_.end(),
                                       [](const ManagedTask& t) { return !IsActiveState(t.state); });
        if (done == tasks_.end()) {
            return Result<ManagedTask>::Failure(
                MakeError(core::ErrorCode::kResourceBusy, "Maximum active tasks reached"));
        }
        tasks_.erase(done);
    }

    ManagedTask task;
    task.task_id = next_id_++;
    task.kind = kind;
    task.label = label;
    task.state = TaskState::kQueued;
    task.created_at_unix_seconds = now_unix_seconds;
    task.updated_at_unix_seconds = now_unix_seconds;
    tasks_.push_back(task);
    return Result<ManagedTask>::Success(task);
}

Result<bool> TaskManager::Start(std::uint64_t task_id, std::uint64_t now_unix_seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto* task = FindUnlocked(task_id);
    if (!task) return Result<bool>::Failure(MakeError(ErrorCode::kTargetNotFound, "Task not found"));
    if (task->state != TaskState::kQueued) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidStateTransition, "Only queued tasks can start"));
    }
    task->state = TaskState::kRunning;
    task->updated_at_unix_seconds = now_unix_seconds;
    return Result<bool>::Success(true);
}

Result<bool> TaskManager::ReportProgress(std::uint64_t task_id,
                                         int progress_percent,
                                         std::uint64_t now_unix_seconds) {
    if (progress_percent < -1 || progress_percent > 100) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Progress must be -1 or 0..100"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto* task = FindUnlocked(task_id);
    if (!task) return Result<bool>::Failure(MakeError(ErrorCode::kTargetNotFound, "Task not found"));
    if (task->state != TaskState::kRunning) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidStateTransition, "Task is not running"));
    }
    if (progress_percent >= 0 && task->progress_percent >= 0 &&
        progress_percent < task->progress_percent) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Progress cannot regress"));
    }
    task->progress_percent = progress_percent;
    task->updated_at_unix_seconds = now_unix_seconds;
    return Result<bool>::Success(true);
}

Result<bool> TaskManager::RequestCancel(std::uint64_t task_id, std::uint64_t now_unix_seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto* task = FindUnlocked(task_id);
    if (!task) return Result<bool>::Failure(MakeError(ErrorCode::kTargetNotFound, "Task not found"));
    if (!IsActiveState(task->state)) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidStateTransition, "Task is already finished"));
    }
    task->cancel_requested = true;
    task->updated_at_unix_seconds = now_unix_seconds;
    return Result<bool>::Success(true);
}

Result<bool> TaskManager::Complete(std::uint64_t task_id, std::uint64_t now_unix_seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto* task = FindUnlocked(task_id);
    if (!task) return Result<bool>::Failure(MakeError(ErrorCode::kTargetNotFound, "Task not found"));
    if (task->state != TaskState::kRunning) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidStateTransition, "Only running tasks can complete"));
    }
    task->state = TaskState::kCompleted;
    task->progress_percent = 100;
    task->updated_at_unix_seconds = now_unix_seconds;
    return Result<bool>::Success(true);
}

Result<bool> TaskManager::Fail(std::uint64_t task_id,
                               const std::string& error_message,
                               std::uint64_t now_unix_seconds) {
    if (!IsPrintable(error_message, 160)) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidArgument, "Error message contains invalid characters"));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto* task = FindUnlocked(task_id);
    if (!task) return Result<bool>::Failure(MakeError(ErrorCode::kTargetNotFound, "Task not found"));
    if (!IsActiveState(task->state)) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidStateTransition, "Task is already finished"));
    }
    task->state = TaskState::kFailed;
    task->error_message = error_message;
    task->updated_at_unix_seconds = now_unix_seconds;
    return Result<bool>::Success(true);
}

Result<bool> TaskManager::MarkCancelled(std::uint64_t task_id, std::uint64_t now_unix_seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto* task = FindUnlocked(task_id);
    if (!task) return Result<bool>::Failure(MakeError(ErrorCode::kTargetNotFound, "Task not found"));
    if (!IsActiveState(task->state)) {
        return Result<bool>::Failure(
            MakeError(ErrorCode::kInvalidStateTransition, "Task is already finished"));
    }
    task->state = TaskState::kCancelled;
    task->cancel_requested = true;
    task->updated_at_unix_seconds = now_unix_seconds;
    return Result<bool>::Success(true);
}

std::size_t TaskManager::RecoverInterrupted(std::uint64_t now_unix_seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::size_t count = 0;
    for (auto& task : tasks_) {
        if (IsActiveState(task.state)) {
            task.state = TaskState::kInterrupted;
            task.error_message = "interrupted_by_restart";
            task.updated_at_unix_seconds = now_unix_seconds;
            ++count;
        }
    }
    return count;
}

std::optional<ManagedTask> TaskManager::Get(std::uint64_t task_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find_if(tasks_.begin(), tasks_.end(),
                                 [task_id](const ManagedTask& t) { return t.task_id == task_id; });
    if (it == tasks_.end()) return std::nullopt;
    return *it;
}

std::vector<ManagedTask> TaskManager::List(std::optional<TaskState> filter) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ManagedTask> out;
    for (const auto& task : tasks_) {
        if (!filter || task.state == *filter) out.push_back(task);
    }
    return out;
}

bool TaskManager::HasActiveTasks() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::any_of(tasks_.begin(), tasks_.end(),
                       [](const ManagedTask& t) { return IsActiveState(t.state); });
}

}  // namespace adamz::core
