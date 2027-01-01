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
        const std::size_t length = i - start;
        if (length == 0 ||
            (length == 1 && value[start] == '.') ||
            (length == 2 && value[start] == '.' && value[start + 1] == '.'))
            return false;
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

    // Allocate lifecycle state before asking the device source to acquire
    // the mount: successful acquisition may reopen a shared read-operation gate.
    try {
        const auto inserted = registrations_.emplace(mount_point, Registration{});
        if (!inserted.second) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kResourceBusy,
                 "This mount point already has an active verified registration.",
                 "registered-backup-mount-lifecycle", false, false});
        }
    } catch (...) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kInternalError,
             "Unable to reserve mount cleanup state before source acquisition.",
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
        registrations_.erase(mount_point);
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kInternalError,
             "Verified mount source threw while acquiring a mount.",
             "registered-backup-mount-lifecycle", false, false});
    }
    if (!acquired.ok()) {
        registrations_.erase(mount_point);
        return core::Result<std::string>::Failure(acquired.error());
    }

    VerifiedBackupMount& mount = acquired.value();
    auto retained = registrations_.find(mount_point);
    if (retained == registrations_.end()) {
        if (mount.directory_fd >= 0) close(mount.directory_fd);
        return core::Result<std::string>::Failure(
            RecoveryRequired("Acquired mount has no reserved cleanup record."));
    }
    retained->second.location = std::move(mount.location);
    retained->second.generation = mount.mount_generation;
    if (mount.directory_fd < 0 || retained->second.generation == 0 ||
        retained->second.location.provider_id.empty() ||
        retained->second.location.opaque_location_id.empty()) {
        if (mount.directory_fd >= 0) close(mount.directory_fd);
        core::Result<bool> quiesced = core::Result<bool>::Failure(
            RecoveryRequired("Invalid acquired mount identity could not be quiesced."));
        try {
            quiesced = source_.QuiesceVerifiedMount(
                mount_point, retained->second.location, retained->second.generation,
                quiesce_timeout_);
        } catch (...) {}
        if (quiesced.ok() && quiesced.value()) {
            registrations_.erase(retained);
            return core::Result<std::string>::Failure(
                Invalid("Verified mount source returned invalid identity; source operations were quiesced."));
        }
        return core::Result<std::string>::Failure(
            RecoveryRequired("Verified mount source returned invalid identity; source cleanup remains pinned for retry."));
    }

    core::Result<bool> registered = [&]() {
        try {
            return directories_.Register(
                retained->second.location, mount.directory_fd, retained->second.generation,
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
        // AcquireVerifiedMount may have reopened a shared source-operation
        // gate. Even though the storage broker transaction failed, that gate
        // must be closed and drained before this mount can be unmounted.
        core::Result<bool> source_quiesced =
            core::Result<bool>::Failure(RecoveryRequired(
                "Storage registration failed and source quiescence is unconfirmed."));
        try {
            source_quiesced = source_.QuiesceVerifiedMount(
                mount_point, retained->second.location, retained->second.generation,
                quiesce_timeout_);
        } catch (...) {
            source_quiesced = core::Result<bool>::Failure(RecoveryRequired(
                "Storage registration failed and source quiescence threw an exception."));
        }
        if (source_quiesced.ok() && source_quiesced.value()) {
            registrations_.erase(mount_point);
            if (!registered.ok())
                return core::Result<std::string>::Failure(registered.error());
            return core::Result<std::string>::Failure(
                Failed("Storage broker declined registration; source operations were safely quiesced."));
        }
        // Keep a source-only pending record. The adapter will retry source
        // quiescence during unmount; no broker unregister is attempted because
        // this registration never became visible in the broker.
        return core::Result<std::string>::Failure(
            RecoveryRequired("Storage registration failed and source operations remain pinned for quiescence retry."));
    }

    // Mark broker ownership immediately after Register succeeds. Destination
    // reference creation can still fail; if its rollback is uncertain, the
    // pending lifecycle record must know that Quiesce/Release must drain and
    // unregister this broker entry even though its opaque token is empty.
    retained->second.broker_registered = true;

    auto rollback_registration = [&]() noexcept {
        if (!retained->second.source_quiesced) {
            try {
                auto quiesced = source_.QuiesceVerifiedMount(
                    mount_point, retained->second.location, retained->second.generation,
                    quiesce_timeout_);
                if (!quiesced.ok() || !quiesced.value()) return false;
                retained->second.source_quiesced = true;
            } catch (...) {
                return false;
            }
        }
        bool unregistered = false;
        try { unregistered = directories_.Unregister(retained->second.location); }
        catch (...) { unregistered = false; }
        if (!unregistered) return false;
        registrations_.erase(retained);
        return true;
    };

    core::Result<std::string> destination =
        core::Result<std::string>::Failure(
            {core::ErrorCode::kIoFailure,
             "Unable to allocate the verified destination reference.",
             "registered-backup-mount-lifecycle", false, false});
    try {
        destination = archive_locations_.MakeDestinationReference(
            retained->second.location, retained->second.generation);
    } catch (...) {
        if (rollback_registration()) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kInternalError,
                 "Destination-reference provider threw; source operations were quiesced and storage registration was rolled back.",
                 "registered-backup-mount-lifecycle", false, false});
        }
        return core::Result<std::string>::Failure(
            RecoveryRequired(
                "Destination-reference provider threw; source quiescence or broker rollback remains pending for retry."));
    }
    if (!destination.ok() || !ValidDestinationReference(destination.value())) {
        const bool malformed = destination.ok();
        if (rollback_registration()) {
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
    if (!found->second.broker_registered) {
        // A failed broker registration can still leave source operations
        // pending. Once the source gate is drained, there is no broker state
        // to quiesce; retain the record until ReleaseMount acknowledges it.
        found->second.broker_quiesced = true;
        return core::Result<bool>::Success(true);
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
    if (!found->second.broker_registered) {
        registrations_.erase(found);
        return core::Result<bool>::Success(true);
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
