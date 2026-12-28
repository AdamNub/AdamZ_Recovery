#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/storage/storage.h"

namespace adamz::storage {

enum class MountState {
    kUnknown,
    kUnmounted,
    kMountedReadOnly,
    kMountedReadWrite,
    kBusy,
    kError,
};

enum class StorageHealth {
    kUnknown,
    kHealthy,
    kLowSpace,
    kDegraded,
};

struct MountSnapshot {
    std::string mount_id;
    StorageLocation location;
    std::string filesystem_type;
    MountState state{MountState::kUnknown};
    StorageHealth health{StorageHealth::kUnknown};
    std::uint64_t total_bytes{0};
    std::uint64_t available_bytes{0};
    std::uint64_t observed_at_unix_seconds{0};
    std::string diagnostic_code;
};

class MountStateMonitor {
public:
    core::Result<bool> Update(MountSnapshot snapshot);
    core::Result<MountSnapshot> Get(const std::string& mount_id) const;
    std::vector<MountSnapshot> List() const;
    bool Remove(const std::string& mount_id);

private:
    static bool IsValid(const MountSnapshot& snapshot);
    mutable std::mutex mutex_;
    std::map<std::string, MountSnapshot> snapshots_;
};

}  // namespace adamz::storage
