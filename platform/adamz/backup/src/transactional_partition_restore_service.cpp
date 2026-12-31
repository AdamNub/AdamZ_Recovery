#include "adamz/backup/transactional_partition_restore_service.h"

#include <algorithm>
#include <set>
#include <utility>

namespace adamz::backup {
namespace {
constexpr std::uint32_t kRestoreChunkBytes = 1024U * 1024U;

core::Error Failure(core::ErrorCode code, const std::string& message) {
    return {code, message, "transactional-partition-restore", false, false};
}

bool SameGeneration(const BackupDeviceSnapshot& left,
                    const BackupDeviceSnapshot& right) {
    return left.identity.verified && right.identity.verified &&
        !left.identity.hardware_id.empty() &&
        left.identity.hardware_id == right.identity.hardware_id &&
        left.catalog_generation != 0 &&
        left.catalog_generation == right.catalog_generation;
}

const BackupItem* FindItem(const BackupManifest& manifest,
                           const std::string& name) {
    const auto found = std::find_if(manifest.items.begin(), manifest.items.end(),
        [&](const BackupItem& item) { return item.logical_partition == name; });
    return found == manifest.items.end() ? nullptr : &*found;
}
}  // namespace

TransactionalPartitionRestoreService::TransactionalPartitionRestoreService(
    IBackupPartitionSource& partitions, IBackupArchiveStore& archive,
    IBackupDigestProvider& digests, ITransactionalPartitionWriter& writer,
    IBackupRestoreApprovalGate& approvals)
    : partitions_(partitions), archive_(archive), digests_(digests),
      writer_(writer), approvals_(approvals) {}

core::Result<bool> TransactionalPartitionRestoreService::VerifySelected(
    const std::string& backup_reference, const BackupManifest& manifest,
    const std::vector<std::string>& selected_partitions) {
    for (const auto& name : selected_partitions) {
        const auto* item = FindItem(manifest, name);
        if (item == nullptr || item->size_bytes == 0 || item->content_digest.size() != 64) {
            return core::Result<bool>::Failure(Failure(
                core::ErrorCode::kIntegrityFailure,
                "Selected partition is missing valid size or digest metadata."));
        }
        auto created = digests_.CreateSha256();
        if (!created.ok()) return core::Result<bool>::Failure(created.error());
        auto digest = std::move(created.value());
        if (!digest) return core::Result<bool>::Failure(Failure(
            core::ErrorCode::kInternalError, "Digest provider returned no session."));

        std::uint64_t offset = 0;
        while (offset < item->size_bytes) {
            const auto length = static_cast<std::uint32_t>(
                std::min<std::uint64_t>(item->size_bytes - offset, kRestoreChunkBytes));
            auto bytes = archive_.ReadChunk(backup_reference, name, offset, length);
            if (!bytes.ok()) return core::Result<bool>::Failure(bytes.error());
            if (bytes.value().size() != length) return core::Result<bool>::Failure(Failure(
                core::ErrorCode::kIntegrityFailure,
                "Backup archive returned a short or missing restore chunk."));
            auto updated = digest->Update(bytes.value());
            if (!updated.ok()) return core::Result<bool>::Failure(updated.error());
            if (!updated.value()) return core::Result<bool>::Failure(Failure(
                core::ErrorCode::kIntegrityFailure, "Restore digest update failed."));
            offset += length;
        }
        auto actual = digest->Finish();
        if (!actual.ok()) return core::Result<bool>::Failure(actual.error());
        if (actual.value() != item->content_digest) return core::Result<bool>::Failure(Failure(
            core::ErrorCode::kIntegrityFailure,
            "Selected backup partition failed SHA-256 verification."));
    }
    return core::Result<bool>::Success(true);
}

core::Result<std::string> TransactionalPartitionRestoreService::Restore(
    const std::string& backup_reference,
    const std::vector<std::string>& selected_partitions,
    const std::string& authorization_reference) {
    if (backup_reference.empty() || backup_reference.size() > 512 ||
        authorization_reference.empty() || authorization_reference.size() > 512 ||
        selected_partitions.empty() || selected_partitions.size() > 256) {
        return core::Result<std::string>::Failure(Failure(
            core::ErrorCode::kInvalidArgument, "Restore request is incomplete or exceeds limits."));
    }
    std::set<std::string> unique;
    for (const auto& name : selected_partitions) {
        if (name.empty() || name.size() > 128 || name == "." || name == ".." ||
            !unique.insert(name).second) {
            return core::Result<std::string>::Failure(Failure(
                core::ErrorCode::kInvalidArgument,
                "Restore selection contains an invalid or duplicate partition."));
        }
    }

    auto initial = partitions_.Snapshot();
    if (!initial.ok()) return core::Result<std::string>::Failure(initial.error());
    if (!initial.value().identity.verified ||
        initial.value().identity.hardware_id.empty() ||
        initial.value().catalog_generation == 0) {
        return core::Result<std::string>::Failure(Failure(
            core::ErrorCode::kPolicyDenied,
            "Restore requires a verified device identity and current partition catalog."));
    }

    auto manifest = archive_.LoadManifest(backup_reference);
    if (!manifest.ok()) return core::Result<std::string>::Failure(manifest.error());
    if (manifest.value().encrypted || !manifest.value().crypto_profile.empty()) {
        return core::Result<std::string>::Failure(Failure(
            core::ErrorCode::kUnsupportedCapability,
            "Encrypted restore requires the reviewed authenticated Vault format."));
    }

    auto verified = VerifySelected(backup_reference, manifest.value(), selected_partitions);
    if (!verified.ok()) return core::Result<std::string>::Failure(verified.error());

    BackupPreflightValidator preflight;
    auto checked = preflight.ValidateRestore(
        initial.value(), manifest.value(), selected_partitions, verified.value());
    if (!checked.ok()) return core::Result<std::string>::Failure(checked.error());

    auto approval = approvals_.ConsumeRestoreApproval(
        authorization_reference, backup_reference, checked.value().hardware_id,
        checked.value().catalog_generation, checked.value().selected_partitions);
    if (!approval.ok()) return core::Result<std::string>::Failure(approval.error());
    if (!approval.value()) return core::Result<std::string>::Failure(Failure(
        core::ErrorCode::kPolicyDenied, "Restore approval was rejected or already consumed."));

    auto before_write = partitions_.Snapshot();
    if (!before_write.ok()) return core::Result<std::string>::Failure(before_write.error());
    if (!SameGeneration(initial.value(), before_write.value())) {
        return core::Result<std::string>::Failure(Failure(
            core::ErrorCode::kPreconditionFailed,
            "Device identity or partition catalog changed before restore began."));
    }

    auto transaction = writer_.BeginRestore(
        before_write.value(), checked.value().selected_partitions);
    if (!transaction.ok()) return core::Result<std::string>::Failure(transaction.error());
    if (transaction.value().empty() || transaction.value().size() > 512) {
        // BeginRestore has already crossed the writer boundary. Even a
        // malformed opaque reference may represent allocated staging state;
        // make a best-effort abort and never silently abandon it.
        auto aborted = writer_.AbortRestore(transaction.value());
        if (!aborted.ok() || !aborted.value()) {
            return core::Result<std::string>::Failure(Failure(
                core::ErrorCode::kRecoveryRequired,
                "Restore writer returned an invalid transaction reference and its staging could not be confirmed aborted."));
        }
        return core::Result<std::string>::Failure(Failure(
            core::ErrorCode::kRecoveryRequired,
            "Restore writer returned an invalid transaction reference; its staging was aborted."));
    }

    const auto abort_with = [&](const core::Error& error) {
        auto aborted = writer_.AbortRestore(transaction.value());
        if (!aborted.ok() || !aborted.value()) {
            return core::Result<std::string>::Failure({
                core::ErrorCode::kRecoveryRequired,
                "Restore failed and staged transaction cleanup also failed: " + error.message,
                "transactional-partition-restore", false, true});
        }
        return core::Result<std::string>::Failure(error);
    };

    for (const auto& name : checked.value().selected_partitions) {
        const auto* item = FindItem(manifest.value(), name);
        auto created = digests_.CreateSha256();
        if (!created.ok()) return abort_with(created.error());
        auto digest = std::move(created.value());
        if (!digest) return abort_with(Failure(
            core::ErrorCode::kInternalError, "Digest provider returned no session."));

        std::uint64_t offset = 0;
        while (offset < item->size_bytes) {
            const auto length = static_cast<std::uint32_t>(
                std::min<std::uint64_t>(item->size_bytes - offset, kRestoreChunkBytes));
            auto bytes = archive_.ReadChunk(backup_reference, name, offset, length);
            if (!bytes.ok()) return abort_with(bytes.error());
            if (bytes.value().size() != length) return abort_with(Failure(
                core::ErrorCode::kIntegrityFailure,
                "Backup archive returned a short chunk during restore."));
            auto hashed = digest->Update(bytes.value());
            if (!hashed.ok()) return abort_with(hashed.error());
            if (!hashed.value()) return abort_with(Failure(
                core::ErrorCode::kIntegrityFailure, "Restore digest update failed."));
            auto written = writer_.WriteChunk(
                transaction.value(), name, offset, bytes.value());
            if (!written.ok()) return abort_with(written.error());
            if (!written.value()) return abort_with(Failure(
                core::ErrorCode::kIoFailure, "Transactional partition writer rejected a chunk."));
            offset += length;
        }
        auto actual = digest->Finish();
        if (!actual.ok()) return abort_with(actual.error());
        if (actual.value() != item->content_digest) return abort_with(Failure(
            core::ErrorCode::kIntegrityFailure,
            "Backup content changed between verification and staged restore."));
    }

    auto final_snapshot = partitions_.Snapshot();
    if (!final_snapshot.ok()) return abort_with(final_snapshot.error());
    if (!SameGeneration(before_write.value(), final_snapshot.value())) {
        return abort_with(Failure(
            core::ErrorCode::kPreconditionFailed,
            "Device identity or partition catalog changed during staged restore."));
    }

    auto committed = writer_.CommitRestore(
        transaction.value(), checked.value().hardware_id,
        checked.value().catalog_generation);
    if (!committed.ok()) return abort_with(committed.error());
    if (committed.value().empty() || committed.value().size() > 512) {
        return core::Result<std::string>::Failure({
            core::ErrorCode::kRecoveryRequired,
            "Restore may have committed, but the writer returned an invalid result reference.",
            "transactional-partition-restore", false, true});
    }
    return committed;
}

}  // namespace adamz::backup
