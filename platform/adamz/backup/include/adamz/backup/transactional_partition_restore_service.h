#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/backup/streaming_backup_service.h"

namespace adamz::backup {

// A writer implementation must stage all writes privately. CommitRestore must
// publish the complete selected partition set atomically, or restore the
// previous contents before returning failure. Implementations that cannot
// guarantee this contract must not be registered as a restore capability.
class ITransactionalPartitionWriter {
public:
    virtual ~ITransactionalPartitionWriter() = default;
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
};

}  // namespace adamz::backup
