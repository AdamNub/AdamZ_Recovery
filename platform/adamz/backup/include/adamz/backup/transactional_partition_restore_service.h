#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/backup/streaming_backup_service.h"

namespace adamz::backup {

// A writer implementation must stage all writes privately and enforce one
// exclusive restore transaction per physical target across every service
// instance and process (a per-object mutex is not sufficient). BeginRestore
// must acquire that target lock, revalidate the supplied verified hardware
// identity/catalog generation while holding it, and retain the lock through
// CommitRestore or a confirmed AbortRestore. It has a strong exception
// guarantee: on an error result or exception it must leave no transaction
// behind and release any acquired lock. After success, the returned reference
// identifies all staging and the held target lock. AbortRestore is idempotent
// and returns true only after cleanup is durable and the lock is released.
// CommitRestore must atomically revalidate the expected hardware identity and
// catalog generation while still holding the lock, then publish the complete
// set atomically or restore the previous contents before returning an error.
// If CommitRestore throws, its outcome is unknown and the caller must report
// recovery-required; the writer must retain enough durable state/locking for
// startup reconciliation. Implementations unable to guarantee these rules
// must not be registered.
class ITransactionalPartitionWriter {
public:
    virtual ~ITransactionalPartitionWriter() = default;
    // Must reconcile every interrupted transaction for this verified target
    // before a new restore can consume approval or begin staging. Return true
    // only when the target is known clean; false/error keeps restore fail-closed.
    virtual core::Result<bool> RecoverPendingTransactions(
        const BackupDeviceSnapshot& snapshot) = 0;

    virtual core::Result<std::string> BeginRestore(
        const BackupDeviceSnapshot& snapshot,
        const std::vector<std::string>& selected_partitions) = 0;
    virtual core::Result<bool> WriteChunk(
        const std::string& transaction_reference,
        const std::string& logical_partition,
        std::uint64_t offset,
        const std::vector<std::uint8_t>& bytes) = 0;
    virtual core::Result<std::string> CommitRestore(
        const std::string& transaction_reference,
        const std::string& expected_hardware_id,
        std::uint64_t expected_catalog_generation) = 0;
    virtual core::Result<bool> AbortRestore(
        const std::string& transaction_reference) = 0;
};

// Restore approvals are distinct from backup-create approvals and are bound
// to the exact archive, hardware identity, catalog generation and selection.
class IBackupRestoreApprovalGate {
public:
    virtual ~IBackupRestoreApprovalGate() = default;
    virtual core::Result<bool> ConsumeRestoreApproval(
        const std::string& authorization_reference,
        const std::string& backup_reference,
        const std::string& hardware_id,
        std::uint64_t catalog_generation,
        const std::vector<std::string>& selected_partitions) = 0;
};

// Verifies selected archive data before opening a writer transaction, then
// streams it again into a staged transaction and verifies the stream before
// commit. The writer contract is the atomicity boundary.
class TransactionalPartitionRestoreService {
public:
    TransactionalPartitionRestoreService(
        IBackupPartitionSource& partitions,
        IBackupArchiveStore& archive,
        IBackupDigestProvider& digests,
        ITransactionalPartitionWriter& writer,
        IBackupRestoreApprovalGate& approvals);

    core::Result<std::string> Restore(
        const std::string& backup_reference,
        const std::vector<std::string>& selected_partitions,
        const std::string& authorization_reference);

private:
    core::Result<bool> VerifySelected(
        const std::string& backup_reference,
        const BackupManifest& manifest,
        const std::vector<std::string>& selected_partitions);

    IBackupPartitionSource& partitions_;
    IBackupArchiveStore& archive_;
    IBackupDigestProvider& digests_;
    ITransactionalPartitionWriter& writer_;
    IBackupRestoreApprovalGate& approvals_;
    std::mutex operation_mutex_;
};

}  // namespace adamz::backup
