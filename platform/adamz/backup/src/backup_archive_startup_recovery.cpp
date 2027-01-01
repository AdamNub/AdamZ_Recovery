#include "adamz/backup/backup_archive_startup_recovery.h"

#include <new>

namespace adamz::backup {
namespace {
core::Error Invalid(const char* message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "backup-startup-recovery", false, false};
}
core::Error NotReady() {
    return {core::ErrorCode::kPreconditionFailed,
            "Backup destination startup recovery has not completed for this mount.",
            "backup-startup-recovery", false, false};
}
core::Error ProviderFailure(const char* message, bool recovery_required = false) {
    return {recovery_required ? core::ErrorCode::kRecoveryRequired
                              : core::ErrorCode::kInternalError,
            message, "backup-startup-recovery", false, recovery_required};
}
bool ValidReference(const std::string& value) {
    if (value.empty() || value.size() > 1024 || value.front() == '/' ||
        value.back() == '/' || value.find("//") != std::string::npos)
        return false;
    std::size_t start = 0;
    while (start < value.size()) {
        const auto end = value.find('/', start);
        const std::size_t component_end =
            end == std::string::npos ? value.size() : end;
        const std::size_t length = component_end - start;
        if (length == 0 ||
            (length == 1 && value[start] == '.') ||
            (length == 2 && value[start] == '.' && value[start + 1] == '.'))
            return false;
        for (std::size_t i = start; i < component_end; ++i) {
            const unsigned char ch = static_cast<unsigned char>(value[i]);
            const bool allowed = (ch >= 'a' && ch <= 'z') ||
                (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                ch == ':' || ch == '.' || ch == '_' || ch == '-';
            if (!allowed) return false;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}
}  // namespace

core::Result<std::uint32_t> BackupArchiveStartupRecovery::RecoverDestination(
    const std::string& destination_reference) {
    if (!ValidReference(destination_reference)) {
        return core::Result<std::uint32_t>::Failure(
            Invalid("A bounded opaque backup destination reference is required."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    ready_destinations_.erase(destination_reference);
    try {
        auto recovered = recovery_.RecoverStaleTransactions(destination_reference);
        if (!recovered.ok()) {
            return core::Result<std::uint32_t>::Failure(recovered.error());
        }
        ready_destinations_.insert(destination_reference);
        return recovered;
    } catch (...) {
        ready_destinations_.erase(destination_reference);
        return core::Result<std::uint32_t>::Failure(
            ProviderFailure("Startup recovery provider threw; destination remains unavailable."));
    }
}

bool BackupArchiveStartupRecovery::IsReady(
    const std::string& destination_reference) const {
    if (!ValidReference(destination_reference)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_destinations_.find(destination_reference) != ready_destinations_.end();
}

core::Result<std::string> BackupArchiveStartupRecovery::BeginIfReady(
    IBackupArchiveStore& archive, const std::string& destination_reference,
    const std::string& hardware_id, std::uint64_t catalog_generation) {
    if (!ValidReference(destination_reference)) {
        return core::Result<std::string>::Failure(
            Invalid("A bounded opaque backup destination reference is required."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (ready_destinations_.find(destination_reference) == ready_destinations_.end()) {
        return core::Result<std::string>::Failure(NotReady());
    }
    try {
        return archive.Begin(destination_reference, hardware_id, catalog_generation);
    } catch (...) {
        // Begin may have created durable staging state before throwing. The
        // transaction reference is unavailable, so do not guess an Abort ID;
        // close admission and require stale-transaction reconciliation.
        ready_destinations_.erase(destination_reference);
        return core::Result<std::string>::Failure(
            ProviderFailure("Archive provider threw while beginning a backup transaction; destination requires reconciliation.", true));
    }
}

bool BackupArchiveStartupRecovery::Invalidate(
    const std::string& destination_reference) {
    if (!ValidReference(destination_reference)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_destinations_.erase(destination_reference) == 1;
}

core::Result<std::uint32_t> StartupGatedBackupArchiveStore::RecoverDestination(
    const std::string& destination_reference) {
    if (!ValidReference(destination_reference)) {
        return core::Result<std::uint32_t>::Failure(
            Invalid("A bounded opaque backup destination reference is required."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    // Close admission before settling any retained transaction. If an abort
    // or stale-stage recovery fails, a previous ready state must not survive.
    recovery_.Invalidate(destination_reference);
    for (auto it = active_transactions_.begin(); it != active_transactions_.end();) {
        if (it->second != destination_reference) {
            ++it;
            continue;
        }
        core::Result<bool> aborted = core::Result<bool>::Failure(
            ProviderFailure("Archive abort provider threw during destination recovery.", true));
        try { aborted = archive_.Abort(it->first); } catch (...) {}
        if (!aborted.ok()) {
            return core::Result<std::uint32_t>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "An active backup transaction could not be settled before destination recovery.",
                 "backup-startup-recovery", false, true});
        }
        // Success(false) means the provider no longer has this transaction
        // (for example, Commit published it before an exception). Continue to
        // stale-stage reconciliation rather than retrying an unknown ID.
        it = active_transactions_.erase(it);
    }
    try {
        return recovery_.RecoverDestination(destination_reference);
    } catch (...) {
        return core::Result<std::uint32_t>::Failure(
            ProviderFailure("Destination recovery threw; destination remains unavailable."));
    }
}

core::Result<std::uint32_t> StartupGatedBackupArchiveStore::InvalidateDestination(
    const std::string& destination_reference) {
    if (!ValidReference(destination_reference)) {
        return core::Result<std::uint32_t>::Failure(
            Invalid("A bounded opaque backup destination reference is required."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    recovery_.Invalidate(destination_reference);
    std::uint32_t aborted_count = 0;
    for (auto it = active_transactions_.begin(); it != active_transactions_.end();) {
        if (it->second != destination_reference) {
            ++it;
            continue;
        }
        core::Result<bool> aborted = core::Result<bool>::Failure(
            ProviderFailure("Archive abort provider threw during destination unmount.", true));
        try { aborted = archive_.Abort(it->first); } catch (...) {}
        if (!aborted.ok()) {
            return core::Result<std::uint32_t>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "An active backup transaction could not be aborted during destination unmount.",
                 "backup-startup-recovery", false, true});
        }
        if (aborted.value()) ++aborted_count;
        // Success(false) confirms there is no live provider transaction left.
        it = active_transactions_.erase(it);
    }
    return core::Result<std::uint32_t>::Success(aborted_count);
}

core::Result<std::string> StartupGatedBackupArchiveStore::Begin(
    const std::string& destination_reference, const std::string& hardware_id,
    std::uint64_t catalog_generation) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto begun = recovery_.BeginIfReady(
        archive_, destination_reference, hardware_id, catalog_generation);
    if (!begun.ok()) return begun;
    if (begun.value().empty() || begun.value().size() > 512) {
        recovery_.Invalidate(destination_reference);
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Archive store returned an invalid transaction reference; transaction state needs reconciliation.",
             "backup-startup-recovery", false, true});
    }
    try {
        const auto inserted = active_transactions_.emplace(
            begun.value(), destination_reference);
        if (!inserted.second) {
            // The returned ID aliases a tracked transaction; aborting it could
            // destroy the existing transaction. Gate the destination until
            // startup recovery reconciles the ambiguous archive state.
            recovery_.Invalidate(destination_reference);
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "Archive store reused an active transaction reference; destination remains gated for reconciliation.",
                 "backup-startup-recovery", false, true});
        }
    } catch (const std::bad_alloc&) {
        core::Result<bool> aborted = core::Result<bool>::Failure(
            ProviderFailure("Transaction tracking allocation failed and rollback is unconfirmed.", true));
        try { aborted = archive_.Abort(begun.value()); } catch (...) {}
        if (!aborted.ok() || !aborted.value()) {
            recovery_.Invalidate(destination_reference);
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "Transaction tracking allocation failed and archive rollback could not be confirmed.",
                 "backup-startup-recovery", false, true});
        }
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kIoFailure,
             "Unable to register the active backup transaction.",
             "backup-startup-recovery", true, false});
    }
    return begun;
}

core::Result<bool> StartupGatedBackupArchiveStore::WriteChunk(
    const std::string& transaction_reference, const std::string& logical_partition,
    std::uint64_t offset, const std::vector<std::uint8_t>& bytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = active_transactions_.find(transaction_reference);
    if (it == active_transactions_.end() || !recovery_.IsReady(it->second)) {
        return core::Result<bool>::Failure(NotReady());
    }
    try { return archive_.WriteChunk(transaction_reference, logical_partition, offset, bytes); }
    catch (...) {
        recovery_.Invalidate(it->second);
        return core::Result<bool>::Failure(
            ProviderFailure("Archive provider threw while writing; destination requires reconciliation.", true));
    }
}

core::Result<std::string> StartupGatedBackupArchiveStore::Commit(
    const std::string& transaction_reference, const BackupManifest& manifest) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = active_transactions_.find(transaction_reference);
    if (it == active_transactions_.end() || !recovery_.IsReady(it->second)) {
        return core::Result<std::string>::Failure(NotReady());
    }
    try {
        auto committed = archive_.Commit(transaction_reference, manifest);
        if (committed.ok()) active_transactions_.erase(it);
        return committed;
    } catch (...) {
        recovery_.Invalidate(it->second);
        return core::Result<std::string>::Failure(
            ProviderFailure("Archive commit threw; publication outcome is unknown and destination requires reconciliation.", true));
    }
}

core::Result<bool> StartupGatedBackupArchiveStore::Abort(
    const std::string& transaction_reference) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = active_transactions_.find(transaction_reference);
    if (it == active_transactions_.end()) {
        return core::Result<bool>::Failure(
            Invalid("Only a transaction reference issued by this runtime may be aborted."));
    }
    const std::string destination_reference = it->second;
    try {
        auto aborted = archive_.Abort(transaction_reference);
        if (aborted.ok() && aborted.value()) {
            active_transactions_.erase(it);
        } else {
            // A failed or negative abort leaves transaction state uncertain.
            // Close the destination until startup recovery settles it.
            recovery_.Invalidate(destination_reference);
            if (aborted.ok()) {
                return core::Result<bool>::Failure(
                    ProviderFailure("Archive abort did not confirm transaction cleanup; destination requires reconciliation.", true));
            }
        }
        return aborted;
    } catch (...) {
        recovery_.Invalidate(destination_reference);
        return core::Result<bool>::Failure(
            ProviderFailure("Archive abort threw; destination requires reconciliation.", true));
    }
}

core::Result<BackupManifest> StartupGatedBackupArchiveStore::LoadManifest(
    const std::string& backup_reference) {
    try { return archive_.LoadManifest(backup_reference); }
    catch (...) {
        return core::Result<BackupManifest>::Failure(
            ProviderFailure("Archive provider threw while loading a backup manifest."));
    }
}

core::Result<std::vector<std::uint8_t>> StartupGatedBackupArchiveStore::ReadChunk(
    const std::string& backup_reference, const std::string& logical_partition,
    std::uint64_t offset, std::uint32_t length) {
    try { return archive_.ReadChunk(backup_reference, logical_partition, offset, length); }
    catch (...) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            ProviderFailure("Archive provider threw while reading backup data."));
    }
}

}  // namespace adamz::backup
