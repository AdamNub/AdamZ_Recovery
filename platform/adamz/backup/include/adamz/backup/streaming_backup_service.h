#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "adamz/backup/backup_preflight.h"

namespace adamz::backup {

// Runtime adapters must resolve every read against the supplied catalog
// generation and re-check the exact block-device identity before I/O.
class IBackupPartitionSource {
public:
    virtual ~IBackupPartitionSource() = default;
    virtual core::Result<BackupDeviceSnapshot> Snapshot() = 0;
    virtual core::Result<std::vector<std::uint8_t>> Read(
        const std::string& logical_partition,
        std::uint64_t catalog_generation,
        std::uint64_t offset,
        std::uint32_t length) = 0;
};

class IBackupDigestSession {
public:
    virtual ~IBackupDigestSession() = default;
    virtual core::Result<bool> Update(const std::vector<std::uint8_t>& bytes) = 0;
    virtual core::Result<std::string> Finish() = 0;
};

class IBackupDigestProvider {
public:
    virtual ~IBackupDigestProvider() = default;
    virtual core::Result<std::unique_ptr<IBackupDigestSession>> CreateSha256() = 0;
};

class IBackupArchiveStore {
public:
    virtual ~IBackupArchiveStore() = default;
    // A returned failure must leave no transaction behind. A thrown
    // exception has an unknown outcome unless the implementation explicitly
    // guarantees otherwise; callers must gate the destination and reconcile
    // stale staging before reopening it.
    // Success must return a unique, non-empty opaque transaction reference
    // for the lifetime of that transaction; never reuse an active reference.
    virtual core::Result<std::string> Begin(
        const std::string& destination_reference,
        const std::string& hardware_id,
        std::uint64_t catalog_generation) = 0;
    virtual core::Result<bool> WriteChunk(
        const std::string& transaction_reference,
        const std::string& logical_partition,
        std::uint64_t offset,
        const std::vector<std::uint8_t>& bytes) = 0;
    // Commit must atomically publish both data and manifest, or publish none.
    virtual core::Result<std::string> Commit(
        const std::string& transaction_reference,
        const BackupManifest& manifest) = 0;
    // Abort is idempotent: Success(true) means this call settled the
    // transaction; Success(false) means the provider no longer has it (for
    // example, it was already committed/aborted); Failure or exception means
    // cleanup is unconfirmed and the destination must remain gated.
    virtual core::Result<bool> Abort(const std::string& transaction_reference) = 0;
    virtual core::Result<BackupManifest> LoadManifest(
        const std::string& backup_reference) = 0;
    virtual core::Result<std::vector<std::uint8_t>> ReadChunk(
        const std::string& backup_reference,
        const std::string& logical_partition,
        std::uint64_t offset,
        std::uint32_t length) = 0;
};

// This gate must validate and consume a one-time approval bound to the exact
// operation, hardware identity, catalog generation, partition set and target.
class IBackupApprovalGate {
public:
    virtual ~IBackupApprovalGate() = default;
    virtual core::Result<bool> ConsumeCreateApproval(
        const std::string& authorization_reference,
        const std::string& hardware_id,
        std::uint64_t catalog_generation,
        const std::vector<std::string>& partitions,
        const std::string& destination_reference) = 0;
};

class IBackupClock {
public:
    virtual ~IBackupClock() = default;
    virtual std::string NowUtc() const = 0;
};

// Streaming backup creation and integrity verification. Restore intentionally
// remains fail-closed until an atomic, revalidated partition-writer adapter is
// implemented and independently tested.
class StreamingBackupService final : public IBackupService {
public:
    StreamingBackupService(IBackupPartitionSource& partitions,
                           IBackupArchiveStore& archive,
                           IBackupDigestProvider& digests,
                           IBackupApprovalGate& approvals,
                           const IBackupClock& clock);

    core::Result<std::string> Create(
        const BackupPlan& plan,
        const std::string& authorization_reference) override;
    core::Result<BackupManifest> Inspect(
        const std::string& backup_reference) override;
    core::Result<bool> Verify(
        const std::string& backup_reference) override;
    core::Result<std::string> Restore(
        const std::string& backup_reference,
        const std::vector<std::string>& selected_partitions,
        const std::string& authorization_reference) override;

private:
    IBackupPartitionSource& partitions_;
    IBackupArchiveStore& archive_;
    IBackupDigestProvider& digests_;
    IBackupApprovalGate& approvals_;
    const IBackupClock& clock_;
};

}  // namespace adamz::backup
