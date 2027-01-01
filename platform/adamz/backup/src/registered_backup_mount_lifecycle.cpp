#include "adamz/backup/registered_backup_mount_lifecycle.h"

#include <unistd.h>

#include <new>
#include <algorithm>
#include <cstdint>
#include <limits>

namespace adamz::backup {
namespace {
core::Error Invalid(const char* message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "registered-backup-mount-lifecycle", false, false};
}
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
        const std::string segment = value.substr(start, i - start);
        if (segment.empty() || segment == "." || segment == "..") return false;
        start = i + 1;
    }
    return value == "/" || start == value.size() + 1;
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

core::Result<std::string>
RegisteredBackupMountLifecycle::RegisterVerifiedMount(
    const std::string& mount_point) {
    if (!ValidMountPoint(mount_point)) {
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
    if (!registered.ok() || !registered.value()) {
        // Registration failure is not assumed to mean either "nothing
        // happened" or "partially installed". Probe the exact location and
        // generation before deciding whether a rollback is required; never
        // unregister a different incarnation that happens to share a key.
        bool our_registration_present = false;
        try {
            auto probe = directories_.OpenLocationDirectory(mount.location);
            if (probe.ok()) {
                our_registration_present =
                    probe.value().mount_generation == mount.mount_generation &&
                    probe.value().mount_identity.filesystem_identity ==
                        mount.mount_identity.filesystem_identity &&
                    probe.value().mount_identity.root_device_id ==
                        mount.mount_identity.root_device_id &&
                    probe.value().mount_identity.root_inode_id ==
                        mount.mount_identity.root_inode_id;
                close(probe.value().fd);
                probe.value().lifetime.reset();
            }
        } catch (...) {
            return core::Result<std::string>::Failure(
                RecoveryRequired("Storage broker registration failed and its state could not be inspected; mount remains pinned."));
        }
        if (!our_registration_present) {
            registrations_.erase(mount_point);
            if (!registered.ok())
                return core::Result<std::string>::Failure(registered.error());
            return core::Result<std::string>::Failure(
                Failed("Storage broker declined registration without installing this mount incarnation."));
        }
        bool rolled_back = false;
        try { rolled_back = directories_.Unregister(mount.location); }
        catch (...) { rolled_back = false; }
        if (rolled_back) {
            registrations_.erase(mount_point);
            if (!registered.ok())
                return core::Result<std::string>::Failure(registered.error());
            return core::Result<std::string>::Failure(
                Failed("Storage broker registration was rolled back after an incomplete result."));
        }
        return core::Result<std::string>::Failure(
            RecoveryRequired("Storage broker partially registered this mount and rollback could not be confirmed; mount remains pinned for cleanup retry."));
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
        // Retain a malformed provider-issued token only as an internal
        // lifecycle key when rollback is uncertain. PrepareUnmount/Quiesce/
        // Release must match it, while the adapter's validation prevents it
        // from reaching archive or participant consumers.
        if (malformed) {
            const auto pending = registrations_.find(mount_point);
            if (pending != registrations_.end())
                pending->second.destination_reference = std::move(destination.value());
        }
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
