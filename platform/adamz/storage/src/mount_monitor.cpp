#include "adamz/storage/mount_monitor.h"

namespace adamz::storage {
namespace {
core::Error Invalid(const std::string& message) {
    return core::Error{core::ErrorCode::kInvalidArgument, message, "", false, false};
}
core::Error Missing(const std::string& message) {
    return core::Error{core::ErrorCode::kTargetNotFound, message, "", false, false};
}
core::Error Stale(const std::string& message) {
    return core::Error{core::ErrorCode::kPreconditionFailed, message, "", false, false};
}
bool HasControl(const std::string& value) {
    for (unsigned char c : value) if (c < 0x20 || c == 0x7f) return true;
    return false;
}
}  // namespace

bool MountStateMonitor::IsValid(const MountSnapshot& snapshot) {
    if (snapshot.mount_id.empty() || snapshot.mount_id.size() > 256 ||
        snapshot.location.provider_id.empty() ||
        snapshot.location.opaque_location_id.empty() ||
        snapshot.filesystem_type.empty() || snapshot.filesystem_type.size() > 64 ||
        snapshot.observed_at_unix_seconds == 0 ||
        snapshot.diagnostic_code.size() > 128 ||
        HasControl(snapshot.mount_id) || HasControl(snapshot.location.provider_id) ||
        HasControl(snapshot.location.opaque_location_id) ||
        HasControl(snapshot.filesystem_type) || HasControl(snapshot.diagnostic_code)) {
        return false;
    }
    if (snapshot.available_bytes > snapshot.total_bytes) return false;
    if (snapshot.state == MountState::kMountedReadWrite && snapshot.total_bytes == 0)
        return false;
    if ((snapshot.state == MountState::kUnmounted || snapshot.state == MountState::kUnknown ||
         snapshot.state == MountState::kBusy || snapshot.state == MountState::kError) &&
        (snapshot.total_bytes != 0 || snapshot.available_bytes != 0)) return false;
    return true;
}

core::Result<bool> MountStateMonitor::Update(MountSnapshot snapshot) {
    if (!IsValid(snapshot)) {
        return core::Result<bool>::Failure(
            Invalid("Mount snapshot is incomplete or internally inconsistent."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = snapshots_.find(snapshot.mount_id);
    if (found != snapshots_.end()) {
        if (found->second.location.provider_id != snapshot.location.provider_id ||
            found->second.location.opaque_location_id != snapshot.location.opaque_location_id) {
            return core::Result<bool>::Failure(
                Invalid("A mount ID cannot be reassigned to a different storage location."));
        }
        if (snapshot.observed_at_unix_seconds < found->second.observed_at_unix_seconds) {
            return core::Result<bool>::Failure(
                Stale("Older mount observations cannot replace newer state."));
        }
    }
    snapshots_[snapshot.mount_id] = std::move(snapshot);
    return core::Result<bool>::Success(true);
}

core::Result<MountSnapshot> MountStateMonitor::Get(
    const std::string& mount_id) const {
    if (mount_id.empty()) {
        return core::Result<MountSnapshot>::Failure(
            Invalid("Mount ID is required."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = snapshots_.find(mount_id);
    if (found == snapshots_.end()) {
        return core::Result<MountSnapshot>::Failure(
            Missing("Mount state is not available."));
    }
    return core::Result<MountSnapshot>::Success(found->second);
}

std::vector<MountSnapshot> MountStateMonitor::List() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<MountSnapshot> result;
    result.reserve(snapshots_.size());
    for (const auto& item : snapshots_) result.push_back(item.second);
    return result;
}

bool MountStateMonitor::Remove(const std::string& mount_id) {
    if (mount_id.empty()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshots_.erase(mount_id) == 1;
}

}  // namespace adamz::storage
