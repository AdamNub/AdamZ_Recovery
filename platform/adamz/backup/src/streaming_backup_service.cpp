#include "adamz/backup/streaming_backup_service.h"

#include <algorithm>
#include <set>
#include <utility>

namespace adamz::backup {
namespace {
constexpr std::uint32_t kChunkBytes = 1024U * 1024U;

core::Error Failure(core::ErrorCode code, const std::string& message) {
    return {code, message, "streaming-backup", false, false};
}


bool ValidName(const std::string& value) {
    if (value.empty() || value.size() > 128 || value == "." || value == "..") return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
               (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
    });
}

bool ValidUtc(const std::string& value) {
    if (value.size() != 20 || value[4] != '-' || value[7] != '-' ||
        value[10] != 'T' || value[13] != ':' || value[16] != ':' || value[19] != 'Z') return false;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (i == 4 || i == 7 || i == 10 || i == 13 || i == 16 || i == 19) continue;
        if (value[i] < '0' || value[i] > '9') return false;
    }
    return true;
}

bool ValidDigest(const std::string& value) {
    return value.size() == 64 &&
        std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return (c >= '0' && c <= '9') ||
                   (c >= 'a' && c <= 'f') ||
                   (c >= 'A' && c <= 'F');
        });
}

bool SameDeviceGeneration(const BackupDeviceSnapshot& a,
                          const BackupDeviceSnapshot& b) {
    return a.identity.verified && b.identity.verified &&
           a.identity.hardware_id == b.identity.hardware_id &&
           a.catalog_generation == b.catalog_generation;
}
}  // namespace

StreamingBackupService::StreamingBackupService(
    IBackupPartitionSource& partitions, IBackupArchiveStore& archive,
    IBackupDigestProvider& digests, IBackupApprovalGate& approvals,
    const IBackupClock& clock)
    : partitions_(partitions), archive_(archive), digests_(digests),
      approvals_(approvals), clock_(clock) {}

core::Result<std::string> StreamingBackupService::Create(
    const BackupPlan& plan, const std::string& authorization_reference) {
    if (authorization_reference.empty() || authorization_reference.size() > 512) {
        return core::Result<std::string>::Failure(
            Failure(core::ErrorCode::kAuthorizationRequired,
                    "A bounded one-time backup authorization reference is required."));
    }

    auto snapshot = partitions_.Snapshot();
    if (!snapshot.ok()) return core::Result<std::string>::Failure(snapshot.error());

    BackupPreflightValidator validator;
    auto preflight = validator.ValidateCreate(snapshot.value(), plan);
    if (!preflight.ok()) return core::Result<std::string>::Failure(preflight.error());

    auto approval = approvals_.ConsumeCreateApproval(
        authorization_reference, preflight.value().hardware_id,
        preflight.value().catalog_generation,
        preflight.value().selected_partitions, plan.destination_reference);
    if (!approval.ok()) return core::Result<std::string>::Failure(approval.error());
    if (!approval.value()) {
        return core::Result<std::string>::Failure(
            Failure(core::ErrorCode::kAuthorizationRequired,
                    "Backup authorization was not accepted."));
    }

    auto transaction = archive_.Begin(plan.destination_reference,
        preflight.value().hardware_id, preflight.value().catalog_generation);
    if (!transaction.ok()) return core::Result<std::string>::Failure(transaction.error());

    if (transaction.value().empty() || transaction.value().size() > 512) {
        return core::Result<std::string>::Failure(
            Failure(core::ErrorCode::kRecoveryRequired,
                    "Archive store returned an invalid transaction reference."));
    }

    const auto abort_with = [&](const core::Error& error) {
        auto aborted = archive_.Abort(transaction.value());
        if (!aborted.ok() || !aborted.value()) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "Backup failed and archive rollback could not be confirmed.",
                 "streaming-backup", false, true});
        }
        return core::Result<std::string>::Failure(error);
    };

    BackupManifest manifest;
    manifest.device_identity = preflight.value().hardware_id;
    manifest.created_at_utc = clock_.NowUtc();
    manifest.encrypted = false;
    if (!ValidUtc(manifest.created_at_utc)) {
        return abort_with(Failure(core::ErrorCode::kPreconditionFailed,
                                  "Trusted clock did not provide a UTC timestamp."));
    }

    for (const auto& name : preflight.value().selected_partitions) {
        const auto partition = std::find_if(snapshot.value().partitions.begin(),
            snapshot.value().partitions.end(),
            [&](const recovery::PartitionInfo& item) { return item.logical_name == name; });
        if (partition == snapshot.value().partitions.end() || partition->size_bytes == 0) {
            return abort_with(Failure(core::ErrorCode::kTargetNotFound,
                                      "Selected partition disappeared from the verified catalog."));
        }

        auto digest_result = digests_.CreateSha256();
        if (!digest_result.ok()) return abort_with(digest_result.error());
        auto digest = std::move(digest_result.value());
        if (!digest) {
            return abort_with(Failure(core::ErrorCode::kInternalError,
                                      "Digest provider returned an empty SHA-256 session."));
        }

        std::uint64_t offset = 0;
        while (offset < partition->size_bytes) {
            const auto remaining = partition->size_bytes - offset;
            const auto length = static_cast<std::uint32_t>(
                std::min<std::uint64_t>(remaining, kChunkBytes));
            auto bytes = partitions_.Read(name, preflight.value().catalog_generation,
                                          offset, length);
            if (!bytes.ok()) return abort_with(bytes.error());
            if (bytes.value().size() != length) {
                return abort_with(Failure(core::ErrorCode::kIoFailure,
                                          "Partition reader returned a short chunk."));
            }
            auto hashed = digest->Update(bytes.value());
            if (!hashed.ok() || !hashed.value()) {
                return abort_with(hashed.ok()
                    ? Failure(core::ErrorCode::kIntegrityFailure, "Digest update failed.")
                    : hashed.error());
            }
            auto written = archive_.WriteChunk(transaction.value(), name, offset,
                                               bytes.value());
            if (!written.ok() || !written.value()) {
                return abort_with(written.ok()
                    ? Failure(core::ErrorCode::kIoFailure, "Archive chunk write failed.")
                    : written.error());
            }
            offset += length;
        }

        auto final_digest = digest->Finish();
        if (!final_digest.ok()) return abort_with(final_digest.error());
        if (!ValidDigest(final_digest.value())) {
            return abort_with(Failure(core::ErrorCode::kIntegrityFailure,
                                      "Digest provider returned an invalid SHA-256 value."));
        }
        manifest.items.push_back({name, partition->size_bytes, final_digest.value()});
    }

    auto final_snapshot = partitions_.Snapshot();
    if (!final_snapshot.ok()) return abort_with(final_snapshot.error());
    if (!SameDeviceGeneration(snapshot.value(), final_snapshot.value())) {
        return abort_with(Failure(core::ErrorCode::kPreconditionFailed,
                                  "Device identity or partition catalog changed during backup."));
    }

    auto committed = archive_.Commit(transaction.value(), manifest);
    if (!committed.ok()) return abort_with(committed.error());
    if (committed.value().empty() || committed.value().size() > 1024) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Archive data may have committed, but its returned reference is invalid.",
             "streaming-backup", false, true});
    }
    return committed;
}

core::Result<BackupManifest> StreamingBackupService::Inspect(
    const std::string& backup_reference) {
    if (backup_reference.empty() || backup_reference.size() > 1024) {
        return core::Result<BackupManifest>::Failure(
            Failure(core::ErrorCode::kInvalidArgument, "Backup reference is invalid."));
    }
    auto manifest = archive_.LoadManifest(backup_reference);
    if (!manifest.ok()) return manifest;
    if (manifest.value().items.empty() || manifest.value().items.size() > 256) {
        return core::Result<BackupManifest>::Failure(
            Failure(core::ErrorCode::kIntegrityFailure, "Backup manifest item count is invalid."));
    }
    return manifest;
}

core::Result<bool> StreamingBackupService::Verify(
    const std::string& backup_reference) {
    auto inspected = Inspect(backup_reference);
    if (!inspected.ok()) return core::Result<bool>::Failure(inspected.error());
    auto snapshot = partitions_.Snapshot();
    if (!snapshot.ok()) return core::Result<bool>::Failure(snapshot.error());
    const auto& manifest = inspected.value();
    if (!snapshot.value().identity.verified ||
        manifest.format_version != 1 ||
        manifest.device_identity != snapshot.value().identity.hardware_id ||
        !ValidUtc(manifest.created_at_utc) || manifest.encrypted ||
        !manifest.crypto_profile.empty()) {
        return core::Result<bool>::Failure(
            Failure(core::ErrorCode::kIntegrityFailure,
                    "Backup manifest identity, format, timestamp, or encryption state is invalid."));
    }

    std::set<std::string> seen;
    for (const auto& item : manifest.items) {
        if (!ValidName(item.logical_partition) || item.size_bytes == 0 ||
            !ValidDigest(item.content_digest) ||
            !seen.insert(item.logical_partition).second) {
            return core::Result<bool>::Failure(
                Failure(core::ErrorCode::kIntegrityFailure,
                        "Backup manifest contains invalid or duplicate partition metadata."));
        }
        const auto target = std::find_if(snapshot.value().partitions.begin(),
            snapshot.value().partitions.end(), [&](const recovery::PartitionInfo& p) {
                return p.logical_name == item.logical_partition;
            });
        if (target == snapshot.value().partitions.end() ||
            target->size_bytes != item.size_bytes) {
            return core::Result<bool>::Failure(
                Failure(core::ErrorCode::kDeviceIdentityMismatch,
                        "Backup partition set or sizes do not match the current device."));
        }
    }

    for (const auto& item : manifest.items) {
        auto digest_result = digests_.CreateSha256();
        if (!digest_result.ok()) return core::Result<bool>::Failure(digest_result.error());
        auto digest = std::move(digest_result.value());
        if (!digest) {
            return core::Result<bool>::Failure(
                Failure(core::ErrorCode::kInternalError, "Digest provider returned no session."));
        }
        std::uint64_t offset = 0;
        while (offset < item.size_bytes) {
            const auto length = static_cast<std::uint32_t>(
                std::min<std::uint64_t>(item.size_bytes - offset, kChunkBytes));
            auto bytes = archive_.ReadChunk(backup_reference, item.logical_partition,
                                            offset, length);
            if (!bytes.ok()) return core::Result<bool>::Failure(bytes.error());
            if (bytes.value().size() != length) {
                return core::Result<bool>::Failure(
                    Failure(core::ErrorCode::kIntegrityFailure,
                            "Backup archive returned a short or missing chunk."));
            }
            auto updated = digest->Update(bytes.value());
            if (!updated.ok() || !updated.value()) {
                return core::Result<bool>::Failure(updated.ok()
                    ? Failure(core::ErrorCode::kIntegrityFailure, "Digest update failed.")
                    : updated.error());
            }
            offset += length;
        }
        auto actual = digest->Finish();
        if (!actual.ok()) return core::Result<bool>::Failure(actual.error());
        if (actual.value() != item.content_digest) {
            return core::Result<bool>::Failure(
                Failure(core::ErrorCode::kIntegrityFailure,
                        "Backup content digest does not match its manifest."));
        }
    }

    auto final_snapshot = partitions_.Snapshot();
    if (!final_snapshot.ok()) return core::Result<bool>::Failure(final_snapshot.error());
    if (!SameDeviceGeneration(snapshot.value(), final_snapshot.value())) {
        return core::Result<bool>::Failure(
            Failure(core::ErrorCode::kPreconditionFailed,
                    "Device identity or partition catalog changed during verification."));
    }
    return core::Result<bool>::Success(true);
}

core::Result<std::string> StreamingBackupService::Restore(
    const std::string& backup_reference,
    const std::vector<std::string>& selected_partitions,
    const std::string& authorization_reference) {
    (void)backup_reference;
    (void)selected_partitions;
    (void)authorization_reference;
    return core::Result<std::string>::Failure(
        Failure(core::ErrorCode::kUnsupportedCapability,
                "Restore remains disabled until a transactional, generation-checked partition writer is implemented."));
}

}  // namespace adamz::backup
