#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "adamz/backup/streaming_backup_service.h"

namespace adamz::backup {

// Implemented by archive stores that can remove only abandoned staging data.
// The caller supplies an opaque, trusted destination reference.
class IBackupArchiveStartupRecovery {
public:
    virtual ~IBackupArchiveStartupRecovery() = default;
    virtual core::Result<std::uint32_t> RecoverStaleTransactions(
        const std::string& destination_reference) = 0;
};

// A mount-lifecycle adapter must call RecoverDestination after mounting a
// backup destination and before exposing it as available for new backups.
// Failed recovery never marks the destination ready.
class BackupArchiveStartupRecovery {
public:
    explicit BackupArchiveStartupRecovery(IBackupArchiveStartupRecovery& recovery)
        : recovery_(recovery) {}

    core::Result<std::uint32_t> RecoverDestination(
        const std::string& destination_reference);
    bool IsReady(const std::string& destination_reference) const;
    bool Invalidate(const std::string& destination_reference);

    // Serializes the readiness check with mount invalidation so a new archive
    // cannot begin in the gap between checking and delegating to the store.
    core::Result<std::string> BeginIfReady(
        IBackupArchiveStore& archive, const std::string& destination_reference,
        const std::string& hardware_id, std::uint64_t catalog_generation) const;

private:
    IBackupArchiveStartupRecovery& recovery_;
    mutable std::mutex mutex_;
    std::set<std::string> ready_destinations_;
};

// Guards creation against a destination whose stale-transaction recovery has
// not succeeded for its current mount lifecycle. Reads and verification are
// delegated unchanged; restore remains separately fail-closed.
class StartupGatedBackupArchiveStore final : public IBackupArchiveStore {
public:
    StartupGatedBackupArchiveStore(IBackupArchiveStore& archive,
                                   const BackupArchiveStartupRecovery& recovery)
        : archive_(archive), recovery_(recovery) {}

    // Mount lifecycle must use these methods rather than calling the readiness
    // gate directly. Unmount invalidates readiness and aborts active transactions.
    core::Result<std::uint32_t> RecoverDestination(
        const std::string& destination_reference);
    core::Result<std::uint32_t> InvalidateDestination(
        const std::string& destination_reference);

    core::Result<std::string> Begin(const std::string& destination_reference,
                                    const std::string& hardware_id,
                                    std::uint64_t catalog_generation) override;
    core::Result<bool> WriteChunk(const std::string& transaction_reference,
                                  const std::string& logical_partition,
                                  std::uint64_t offset,
                                  const std::vector<std::uint8_t>& bytes) override;
    core::Result<std::string> Commit(const std::string& transaction_reference,
                                     const BackupManifest& manifest) override;
    core::Result<bool> Abort(const std::string& transaction_reference) override;
    core::Result<BackupManifest> LoadManifest(
        const std::string& backup_reference) override;
    core::Result<std::vector<std::uint8_t>> ReadChunk(
        const std::string& backup_reference,
        const std::string& logical_partition,
        std::uint64_t offset, std::uint32_t length) override;

private:
    IBackupArchiveStore& archive_;
    const BackupArchiveStartupRecovery& recovery_;
    std::mutex mutex_;
    std::map<std::string, std::string> active_transactions_;
};

}  // namespace adamz::backup
