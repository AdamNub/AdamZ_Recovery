#include "adamz/backup/backup_mount_lifecycle_adapter.h"

#include "adamz/backup/backup_mount_lifecycle.h"

#include <exception>
#include <algorithm>
#include <cstdint>
#include <limits>

namespace {
bool ValidMountPoint(const std::string& value) {
    if (value == "/") return true;
    if (value.empty() || value.size() > 512 || value.front() != '/' ||
        (value.size() > 1 && value.back() == '/')) return false;
    std::size_t start = 1;
    for (std::size_t i = 1; i <= value.size(); ++i) {
        if (i < value.size() && value[i] != '/') {
            const unsigned char ch = static_cast<unsigned char>(value[i]);
            if (ch < 0x20 || ch == 0x7f) return false;
            continue;
        }
        const std::size_t length = i - start;
        if (length == 0 ||
            (length == 1 && value[start] == '.') ||
            (length == 2 && value[start] == '.' && value[start + 1] == '.'))
            return false;
        start = i + 1;
    }
    return value == "/" || start == value.size() + 1;
}
bool ValidOpaqueDestination(const std::string& value) {
    if (value.empty() || value.size() > 1024 || value == "." || value == "..")
        return false;
    // The production archive-location provider emits a versioned, slash-
    // separated opaque token. Validate its fields rather than treating it as
    // a filesystem path; configured legacy tokens remain single components.
    constexpr char prefix[] = "adb-dest-v1/";
    if (value.compare(0, sizeof(prefix) - 1, prefix) == 0) {
        const std::size_t first = value.find('/', sizeof(prefix) - 1);
        const std::size_t second = first == std::string::npos
            ? std::string::npos : value.find('/', first + 1);
        if (first == std::string::npos || second == std::string::npos ||
            value.find('/', second + 1) != std::string::npos) return false;
        const std::string provider = value.substr(sizeof(prefix) - 1,
                                                   first - (sizeof(prefix) - 1));
        const std::string location = value.substr(first + 1, second - first - 1);
        const std::string generation = value.substr(second + 1);
        const auto valid_hex = [](const std::string& field) {
            return !field.empty() && field.size() <= 512 && field.size() % 2 == 0 &&
                std::all_of(field.begin(), field.end(), [](unsigned char ch) {
                    return (ch >= '0' && ch <= '9') ||
                           (ch >= 'a' && ch <= 'f') ||
                           (ch >= 'A' && ch <= 'F');
                });
        };
        if (!valid_hex(provider) || !valid_hex(location) ||
            generation.empty() || generation.size() > 20 ||
            (generation.size() > 1 && generation.front() == '0')) return false;
        std::uint64_t parsed = 0;
        for (unsigned char ch : generation) {
            if (ch < '0' || ch > '9') return false;
            const std::uint64_t digit = ch - '0';
            if (parsed > (std::numeric_limits<std::uint64_t>::max() - digit) / 10)
                return false;
            parsed = parsed * 10 + digit;
        }
        return parsed != 0;
    }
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
    // A failed drain leaves a live C callback and trusted mount registration.
    // Destroying this context would create a dangling callback; fail closed.
    if (!Shutdown()) std::terminate();
}

bool BackupMountLifecycleAdapter::Register() {
    std::lock_guard<std::mutex> lock(registration_mutex_);
    if (shutting_down_) return false;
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

bool BackupMountLifecycleAdapter::Unregister() {
    return Shutdown();
}

bool BackupMountLifecycleAdapter::DetachCallbacks() {
    // The C bridge drains callback leases before returning. Do not hold either
    // adapter mutex while waiting, since an in-flight callback may need it.
    {
        std::lock_guard<std::mutex> lock(registration_mutex_);
        if (!registered_) return true;
    }
    if (adamz_backup_unregister_mount_lifecycle(this) != 1) return false;
    std::lock_guard<std::mutex> lock(registration_mutex_);
    registered_ = false;
    return true;
}

bool BackupMountLifecycleAdapter::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(registration_mutex_);
        shutting_down_ = true;
    }
    // Keep the callback guard installed until every destination is released.
    // If a drain fails, TWRP must still receive unmount notifications and be
    // able to refuse the physical unmount while the owner retries Shutdown().
    try {
        for (;;) {
            std::string mount_point;
            {
                std::lock_guard<std::mutex> lock(callback_mutex_);
                if (active_mounts_.empty()) break;
                mount_point = active_mounts_.begin()->first;
            }
            if (OnUnmount(mount_point.c_str()) != ADAMZ_BACKUP_MOUNT_READY)
                return false;
        }
        return DetachCallbacks();
    } catch (...) {
        // Keep the C callback registered if any lock, allocation or provider
        // operation fails; TWRP must continue to refuse unsafe unmounts.
        return false;
    }
}

int BackupMountLifecycleAdapter::MountThunk(void* context, const char* mount_point) {
    if (context == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    try {
        return static_cast<BackupMountLifecycleAdapter*>(context)->OnMount(mount_point);
    } catch (...) {
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }
}

int BackupMountLifecycleAdapter::UnmountThunk(void* context, const char* mount_point) {
    if (context == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    try {
        return static_cast<BackupMountLifecycleAdapter*>(context)->OnUnmount(mount_point);
    } catch (...) {
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }
}

int BackupMountLifecycleAdapter::OnMount(const char* mount_point) {
    if (mount_point == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    std::lock_guard<std::mutex> callback_lock(callback_mutex_);
    {
        std::lock_guard<std::mutex> registration_lock(registration_mutex_);
        if (shutting_down_) return ADAMZ_BACKUP_MOUNT_FAILED;
    }
    const std::string mount(mount_point);
    const auto existing = active_mounts_.find(mount);
    if (existing != active_mounts_.end()) {
        return existing->second.ready ? ADAMZ_BACKUP_MOUNT_READY
                                       : ADAMZ_BACKUP_MOUNT_FAILED;
    }

    std::string destination_reference;
    if (registration_ == nullptr) {
        if (!resolver_.ResolveOpaqueDestination(mount, &destination_reference))
            return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
        // Resolver implementations are an extension boundary. Never pass an
        // arbitrary path or malformed identifier into the archive store.
        if (!ValidOpaqueDestination(destination_reference))
            return ADAMZ_BACKUP_MOUNT_FAILED;
    }

    // Allocate lifecycle tracking before acquiring a verified descriptor. This
    // ensures every successful registration remains discoverable for rollback
    // and for a later Shutdown() retry, even if recovery or a participant throws.
    try {
        active_mounts_.emplace(mount, ActiveMount{destination_reference, false});
    } catch (...) {
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }

    auto cleanup = [&]() noexcept {
        try {
            const int result = OnUnmountLocked(mount);
            if (result == ADAMZ_BACKUP_MOUNT_NOT_HANDLED) {
                active_mounts_.erase(mount);
                return true;
            }
            return result == ADAMZ_BACKUP_MOUNT_READY;
        } catch (...) {
            // Keep the pending entry. Shutdown() can retry after the provider
            // or filesystem failure has cleared.
            return false;
        }
    };

    if (registration_ != nullptr) {
        try {
            auto registered = registration_->RegisterVerifiedMount(mount);
            if (!registered.ok()) {
                if (registered.error().code == core::ErrorCode::kTargetNotFound) {
                    active_mounts_.erase(mount);
                    return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
                }
                // A provider may report recovery-required after a partial
                // registration. Attempt rollback and retain the pending entry
                // if cleanup cannot be confirmed.
                cleanup();
                return ADAMZ_BACKUP_MOUNT_FAILED;
            }
            active_mounts_.find(mount)->second.destination_reference =
                std::move(registered.value());
            destination_reference = active_mounts_.find(mount)->second.destination_reference;
            // Treat the registrar as an extension boundary too. Keep its
            // registration tracked so the normal rollback path can release it,
            // but do not let an invalid reference reach archive recovery.
            if (!ValidOpaqueDestination(destination_reference)) {
                cleanup();
                return ADAMZ_BACKUP_MOUNT_FAILED;
            }
        } catch (...) {
            cleanup();
            return ADAMZ_BACKUP_MOUNT_FAILED;
        }
    }

    try {
        const auto recovered = archive_.RecoverDestination(destination_reference);
        if (!recovered.ok()) {
            cleanup();
            return ADAMZ_BACKUP_MOUNT_FAILED;
        }

        if (participant_ != nullptr) {
            const auto participant_recovered =
                participant_->OnDestinationMounted(destination_reference);
            if (!participant_recovered.ok()) {
                cleanup();
                return ADAMZ_BACKUP_MOUNT_FAILED;
            }
        }

        const auto active = active_mounts_.find(mount);
        if (active == active_mounts_.end())
            return ADAMZ_BACKUP_MOUNT_FAILED;
        active->second.ready = true;
        return ADAMZ_BACKUP_MOUNT_READY;
    } catch (...) {
        cleanup();
        return ADAMZ_BACKUP_MOUNT_FAILED;
    }
}

int BackupMountLifecycleAdapter::OnUnmount(const char* mount_point) {
    if (mount_point == nullptr) return ADAMZ_BACKUP_MOUNT_FAILED;
    std::lock_guard<std::mutex> callback_lock(callback_mutex_);
    return OnUnmountLocked(mount_point);
}

int BackupMountLifecycleAdapter::OnUnmountLocked(const std::string& mount) {
    std::string destination_reference;
    const auto active = active_mounts_.find(mount);
    auto invalidate_admission = [&](const std::string& reference) {
        if (!ValidOpaqueDestination(reference)) return true;
        if (participant_ != nullptr &&
            (active == active_mounts_.end() || !active->second.participant_unmounted)) {
            const auto invalidated = participant_->OnDestinationUnmounting(reference);
            if (!invalidated.ok() || !invalidated.value()) return false;
            if (active != active_mounts_.end())
                active->second.participant_unmounted = true;
        }
        if (active == active_mounts_.end() || !active->second.archive_invalidated) {
            const auto invalidated = archive_.InvalidateDestination(reference);
            // The returned count is the number of aborted transactions; zero
            // is a successful invalidation when no transaction was active.
            if (!invalidated.ok()) return false;
            if (active != active_mounts_.end())
                active->second.archive_invalidated = true;
        }
        return true;
    };

    if (registration_ != nullptr) {
        auto prepared = registration_->PrepareUnmount(mount, &destination_reference);
        if (!prepared.ok()) {
            // Even when source quiescence fails, close backup admission first.
            // Record completed invalidations so a later retry never invokes a
            // participant twice after a partial teardown.
            if (destination_reference.empty() && active != active_mounts_.end())
                destination_reference = active->second.destination_reference;
            if (!invalidate_admission(destination_reference))
                return ADAMZ_BACKUP_MOUNT_FAILED;
            return ADAMZ_BACKUP_MOUNT_FAILED;
        }
        if (!prepared.value()) return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    } else if (!resolver_.ResolveOpaqueDestination(mount, &destination_reference)) {
        return ADAMZ_BACKUP_MOUNT_NOT_HANDLED;
    }

    // A malformed reference may still belong to a partially registered mount.
    // Drain and release that registration, but never forward it to consumers.
    if (!invalidate_admission(destination_reference))
        return ADAMZ_BACKUP_MOUNT_FAILED;

    if (registration_ != nullptr) {
        auto quiesced = registration_->QuiesceMount(mount, destination_reference);
        if (!quiesced.ok() || !quiesced.value())
            return ADAMZ_BACKUP_MOUNT_FAILED;
        auto released = registration_->ReleaseMount(mount, destination_reference);
        if (!released.ok() || !released.value())
            return ADAMZ_BACKUP_MOUNT_FAILED;
    }
    active_mounts_.erase(mount);
    return ADAMZ_BACKUP_MOUNT_READY;
}
}  // namespace adamz::backup
