#include "adamz/backup/registered_backup_mount_lifecycle.h"

#include <unistd.h>

#include <new>

namespace adamz::backup {
namespace {
core::Error Invalid(const char* message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "registered-backup-mount-lifecycle", false, false};
}
core::Error Failed(const char* message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "registered-backup-mount-lifecycle", false, false};
}
core::Error RecoveryRequired(const char* message) {
    return {core::ErrorCode::kRecoveryRequired, message,
            "registered-backup-mount-lifecycle", false, true};
}
bool ValidDestinationReference(const std::string& value) {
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

core::Result<std::string>
RegisteredBackupMountLifecycle::RegisterVerifiedMount(
    const std::string& mount_point) {
    if (mount_point.empty() || mount_point.size() > 512 ||
        mount_point.front() != '/') {
        return core::Result<std::string>::Failure(
            Invalid("A validated absolute TWRP mount point is required."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (registrations_.find(mount_point) != registrations_.end()) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kResourceBusy,
             "This mount point already has an active verified registration.",
             "registered-backup-mount-lifecycle", false, false});
    }

    core::Result<VerifiedBackupMount> acquired =
        core::Result<VerifiedBackupMount>::Failure(
            {core::ErrorCode::kInternalError,
             "Verified mount acquisition failed unexpectedly.",
             "registered-backup-mount-lifecycle", false, false});
    try {
        acquired = source_.AcquireVerifiedMount(mount_point);
    } catch (...) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kInternalError,
             "Verified mount source threw while acquiring a mount.",
             "registered-backup-mount-lifecycle", false, false});
    }
    if (!acquired.ok())
        return core::Result<std::string>::Failure(acquired.error());

    const VerifiedBackupMount& mount = acquired.value();
    if (mount.directory_fd < 0 || mount.mount_generation == 0 ||
        mount.location.provider_id.empty() ||
        mount.location.opaque_location_id.empty()) {
        if (mount.directory_fd >= 0) close(mount.directory_fd);
        return core::Result<std::string>::Failure(
            Invalid("Verified mount source returned an invalid descriptor or identity."));
    }

    // Retain a lifecycle record before registering the descriptor. If a later
    // provider operation fails and broker rollback is uncertain, PrepareUnmount
    // can still find this mount and retry quiescence/release.
    try {
        const auto inserted = registrations_.emplace(mount_point, Registration{
            mount.location, mount.mount_generation, std::string{}, false, false});
        if (!inserted.second) {
            close(mount.directory_fd);
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kResourceBusy,
                 "This mount point already has an active verified registration.",
                 "registered-backup-mount-lifecycle", false, false});
        }
    } catch (...) {
        close(mount.directory_fd);
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kInternalError,
             "Unable to retain the verified mount lifecycle record.",
             "registered-backup-mount-lifecycle", false, false});
    }

    core::Result<bool> registered = [&]() {
        try {
            return directories_.Register(
                mount.location, mount.directory_fd, mount.mount_generation,
                mount.mount_identity);
        } catch (...) {
            return core::Result<bool>::Failure(
                {core::ErrorCode::kInternalError,
                 "Storage directory registration threw an exception.",
                 "registered-backup-mount-lifecycle", false, false});
        }
    }();
    close(mount.directory_fd);
    if (!registered.ok()) {
        registrations_.erase(mount_point);
        return core::Result<std::string>::Failure(registered.error());
    }

    core::Result<std::string> destination =
        core::Result<std::string>::Failure(
            {core::ErrorCode::kIoFailure,
             "Unable to allocate the verified destination reference.",
             "registered-backup-mount-lifecycle", false, false});
    try {
        destination = archive_locations_.MakeDestinationReference(
            mount.location, mount.mount_generation);
    } catch (...) {
        bool rolled_back = false;
        try { rolled_back = directories_.Unregister(mount.location); } catch (...) {}
        if (rolled_back) {
            registrations_.erase(mount_point);
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kInternalError,
                 "Destination-reference provider threw; storage registration was rolled back.",
                 "registered-backup-mount-lifecycle", false, false});
        }
        return core::Result<std::string>::Failure(
            RecoveryRequired(
                "Destination-reference provider threw and storage registration rollback could not be confirmed."));
    }
    if (!destination.ok() || !ValidDestinationReference(destination.value())) {
        const bool malformed = destination.ok();
        bool rolled_back = false;
        try { rolled_back = directories_.Unregister(mount.location); } catch (...) {}
        if (rolled_back) {
            registrations_.erase(mount_point);
            return core::Result<std::string>::Failure(
                malformed ? Invalid("Destination-reference provider returned a malformed opaque identifier.")
                          : destination.error());
        }
        // Keep the source/broker registration tracked with an empty reference.
        // The adapter can still quiesce and release it without forwarding the
        // malformed value to archive code.
        return core::Result<std::string>::Failure(
            RecoveryRequired("Destination-reference creation failed or returned malformed data and storage registration rollback could not be confirmed."));
    }

    auto retained = registrations_.find(mount_point);
    if (retained == registrations_.end()) {
        // This should be impossible while mutex_ is held, but do not release an
        // untracked descriptor registration if internal state is inconsistent.
        return core::Result<std::string>::Failure(
            RecoveryRequired("Verified mount lifecycle record disappeared after storage registration."));
    }
    retained->second.destination_reference = destination.value();
    return core::Result<std::string>::Success(retained->second.destination_reference);
}

core::Result<bool> RegisteredBackupMountLifecycle::PrepareUnmount(
    const std::string& mount_point, std::string* destination_reference) {
    if (destination_reference == nullptr ||
        quiesce_timeout_ <= std::chrono::milliseconds::zero()) {
        return core::Result<bool>::Failure(
            Invalid("A destination-reference output is required."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = registrations_.find(mount_point);
    if (found == registrations_.end())
        return core::Result<bool>::Success(false);

    *destination_reference = found->second.destination_reference;
    if (!found->second.source_quiesced) {
        core::Result<bool> quiesced = core::Result<bool>::Failure(
            {core::ErrorCode::kInternalError,
             "Verified mount source quiescence failed unexpectedly.",
             "registered-backup-mount-lifecycle", false, false});
        try {
            quiesced = source_.QuiesceVerifiedMount(
                mount_point, found->second.location, found->second.generation,
                quiesce_timeout_);
        } catch (...) {
            return core::Result<bool>::Failure(
                {core::ErrorCode::kInternalError,
                 "Verified mount source threw while draining mount operations.",
                 "registered-backup-mount-lifecycle", false, false});
        }
        if (!quiesced.ok())
            return core::Result<bool>::Failure(quiesced.error());
        if (!quiesced.value()) {
            return core::Result<bool>::Failure(
                Failed("Verified mount source did not confirm operation quiescence."));
        }
        found->second.source_quiesced = true;
    }
    return core::Result<bool>::Success(true);
}

core::Result<bool> RegisteredBackupMountLifecycle::QuiesceMount(
    const std::string& mount_point, const std::string& destination_reference) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = registrations_.find(mount_point);
    if (found == registrations_.end()) return core::Result<bool>::Success(false);
    if (found->second.destination_reference != destination_reference ||
        !found->second.source_quiesced) {
        return core::Result<bool>::Failure(
            Failed("Broker quiescence requires the exact source-quiesced mount."));
    }
    if (!found->second.broker_quiesced) {
        bool drained = false;
        try {
            drained = directories_.Quiesce(
                found->second.location, found->second.generation,
                quiesce_timeout_);
        } catch (...) {
            return core::Result<bool>::Failure(
                RecoveryRequired("Trusted storage broker threw while draining directory handles."));
        }
        if (!drained) {
            return core::Result<bool>::Failure(
                Failed("Trusted storage broker could not drain all open directory handles."));
        }
        found->second.broker_quiesced = true;
    }
    return core::Result<bool>::Success(true);
}

core::Result<bool> RegisteredBackupMountLifecycle::ReleaseMount(
    const std::string& mount_point, const std::string& destination_reference) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = registrations_.find(mount_point);
    if (found == registrations_.end()) return core::Result<bool>::Success(false);
    if (found->second.destination_reference != destination_reference) {
        return core::Result<bool>::Failure(
            Invalid("Mount release does not match its registered destination."));
    }
    if (!found->second.broker_quiesced) {
        return core::Result<bool>::Failure(
            Failed("A mount cannot be unregistered before broker descriptor drain."));
    }
    bool unregistered = false;
    try {
        unregistered = directories_.Unregister(found->second.location);
    } catch (...) {
        return core::Result<bool>::Failure(
            RecoveryRequired("Trusted storage broker threw while releasing the directory registration."));
    }
    if (!unregistered) {
        return core::Result<bool>::Failure(
            Failed("Trusted storage directory registration could not be released."));
    }
    registrations_.erase(found);
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::backup
