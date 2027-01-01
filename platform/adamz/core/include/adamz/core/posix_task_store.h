#pragma once

#include <string>
#include <vector>

#include "adamz/core/task_manager.h"

namespace adamz::core {

// Crash-safe, owner-only POSIX snapshot store for ManagedTask records
// (mode 0600, O_NOFOLLOW, FNV-1a checksum, fsync + atomic rename).
// On load after a crash, queued/running tasks can be marked kInterrupted.
class PosixTaskStore final {
public:
    explicit PosixTaskStore(std::string path);

    Result<std::vector<ManagedTask>> Load() const;
    Result<bool> Save(const std::vector<ManagedTask>& tasks) const;
    const std::string& Path() const noexcept { return path_; }

private:
    std::string path_;
};

}  // namespace adamz::core
