#include "adamz/backup/backup_mount_lifecycle_adapter.h"

#include "adamz/backup/backup_mount_lifecycle.h"

namespace {
bool ValidMountPoint(const std::string& value) {
    if (value.empty() || value.size() > 512 || value.front() != '/' ||
        (value.size() > 1 && value.back() == '/')) return false;
    std::size_t start = 1;
    for (std::size_t i = 1; i <= value.size(); ++i) {
        if (i < value.size() && value[i] != '/') {
            const unsigned char ch = static_cast<unsigned char>(value[i]);
            if (ch < 0x20 || ch == 0x7f) return false;
            continue;
        }
        const std::string segment = value.substr(start, i - start);
        if (segment.empty() || segment == "." || segment == "..") return false;
        start = i + 1;
    }
    return value == "/" || start == value.size() + 1;
}
bool ValidOpaqueDestination(const std::string& value) {
    if (value.empty() || value.size() > 512 || value == "." || value == "..")
        return false;
    for (unsigned char ch : value) {
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == ':' || ch == '.' ||
              ch == '_' || ch == '-')) return false;
    }
    return true;
}
}  // namespace

adamz::backup::ConfiguredBackupMountDestinationResolver::ConfiguredBackupMountDestinationResolver(
    const std::vector<Binding>& bindings) {
    for (const auto& binding : bindings) {
        if (!ValidMountPoint(binding.first) ||
            !ValidOpaqueDestination(binding.second) ||
            !destinations_.emplace(binding.first, binding.second).second) {
            destinations_.clear();
            valid_ = false;
            return;
        }
    }
    if (bindings.empty()) valid_ = false;
}

bool adamz::backup::ConfiguredBackupMountDestinationResolver::ResolveOpaqueDestination(
    const std::string& mount_point, std::string* destination_reference) const {
    if (!valid_ || destination_reference == nullptr) return false;
    const auto found = destinations_.find(mount_point);
    if (found == destinations_.end()) return false;
    *destination_reference = found->second;
    return true;
}

namespace adamz::backup {

BackupMountLifecycleAdapter::~BackupMountLifecycleAdapter() {
    Unregister();
}

bool BackupMountLifecycleAdapter::Register() {
    if (registered_) return true;
    const AdamzBackupMountLifecycleCallbacks callbacks{
        ADAMZ_BACKUP_MOUNT_LIFECYCLE_ABI,
        this,
        &BackupMountLifecycleAdapter::MountThunk,
        &BackupMountLifecycleAdapter::UnmountThunk,
    };
    registered_ = adamz_backup_register_mount_lifecycle(&callbacks) == 1;
    return registered_;
}

void BackupMountLifecycleAdapter::Unregister() {
    if (!registered_) return;
    adamz_backup_unregister_mount_lifecycle(this);
    registered_ = false;
}

int BackupMountLifecycleAdapter::MountThunk(void* context, const char* mount_point) {
    if (context == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    return static_cast<BackupMountLifecycleAdapter*>(context)->OnMount(mount_point);
}

int BackupMountLifecycleAdapter::UnmountThunk(void* context, const char* mount_point) {
    if (context == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    return static_cast<BackupMountLifecycleAdapter*>(context)->OnUnmount(mount_point);
}

int BackupMountLifecycleAdapter::OnMount(const char* mount_point) {
    if (mount_point == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    std::string destination_reference;
    if (!resolver_.ResolveOpaqueDestination(mount_point, &destination_reference))
        return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    const auto recovered = archive_.RecoverDestination(destination_reference);
    if (!recovered.ok()) return ADAMZ_BACKUP_MOUNT_FAILED;
    if (participant_ != nullptr) {
        const auto participant_recovered =
            participant_->OnDestinationMounted(destination_reference);
        if (!participant_recovered.ok()) {
            // Roll back every participant and the partition gate. A participant
            // may have partially recovered before reporting failure.
            participant_->OnDestinationUnmounting(destination_reference);
            archive_.InvalidateDestination(destination_reference);
            return ADAMZ_BACKUP_MOUNT_FAILED;
        }
    }
    return ADAMZ_BACKUP_MOUNT_READY;
}

int BackupMountLifecycleAdapter::OnUnmount(const char* mount_point) {
    if (mount_point == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    std::string destination_reference;
    if (!resolver_.ResolveOpaqueDestination(mount_point, &destination_reference))
        return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    // Invalidate every subsystem even if one reports failure. Unmount must
    // fail closed; neither subsystem may continue admitting new writes.
    bool participant_ok = true;
    if (participant_ != nullptr) {
        const auto invalidated = participant_->OnDestinationUnmounting(destination_reference);
        participant_ok = invalidated.ok() && invalidated.value();
    }
    const auto invalidated = archive_.InvalidateDestination(destination_reference);
    return participant_ok && invalidated.ok()
        ? ADAMZ_BACKUP_MOUNT_READY : ADAMZ_BACKUP_MOUNT_FAILED;
}

}  // namespace adamz::backup
