#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "adamz/backup/posix_file_backup_archive.h"
#include "adamz/storage/posix_read_only_storage_provider.h"

namespace adamz::backup {

// Restore approval is consumed only after the complete archive and selected
// manifest plan have been validated. Implementations must bind the one-time
// approval to every argument, including the manifest digest and mount target.
class IFileRestoreApprovalGate {
public:
    virtual ~IFileRestoreApprovalGate() = default;
    virtual core::Result<bool> ConsumeRestoreApproval(
        const std::string& authorization_reference,
        const std::string& backup_reference,
        const std::string& manifest_digest,
        const std::string& target_reference,
        std::uint64_t target_mount_generation,
        const std::string& new_directory_name,
        const std::vector<std::string>& selected_paths) = 0;
};

// Separate enablement policy: an approval gate or staging implementation alone
// must never make restore available. The port receives the exact archive/manifest
// identity and both mount identities; it returns true only after provenance,
// exclusive target control, durable transaction journaling/startup recovery,
// supported filesystem semantics, and power-loss qualification have passed the
// required production validation gates. The generic POSIX staging provider is
// not sufficient evidence for any of those production gates.
class IFileRestoreEnablementPolicy {
public:
    virtual ~IFileRestoreEnablementPolicy() = default;
    virtual core::Result<bool> IsRestoreEnabled(
        const std::string& backup_reference,
        const std::string& manifest_fingerprint,
        const std::string& backup_destination_reference,
        const storage::StorageLocation& target_location,
        const std::string& target_reference,
        std::uint64_t target_mount_generation) const = 0;
};

struct FileRestoreLimits {
    std::uint32_t chunk_bytes{1024U * 1024U};
    std::size_t max_entries{100000};
    std::size_t max_depth{64};
    std::size_t max_path_bytes{4096};
    std::uint64_t max_total_bytes{4ULL * 1024ULL * 1024ULL * 1024ULL * 1024ULL};
};

// Shared canonical fingerprint used by restore preflight/UI approval and the
// restore service. This binds metadata and every file digest in manifest order.
core::Result<std::string> ComputeFileRestoreManifestFingerprint(
    const FileBackupManifest& manifest, IBackupDigestProvider& digests);

// Supplies a service-private staging namespace on the same filesystem as the target.
// The implementation is a security boundary: it must return a directory that is
// not writable by untrusted users/processes, must hold its namespace lease for
// the operation, and must set private_namespace_verified only after checking
// ownership and isolation. Same-UID privileged code remains inside the trusted
// computing base and must not be treated as an adversary this interface can stop.
struct FileRestoreStagingHandle {
    int fd{-1};
    std::uint64_t mount_generation{0};
    std::shared_ptr<void> lifetime;
    bool private_namespace_verified{false};
};

class IFileRestoreStagingProvider {
public:
    virtual ~IFileRestoreStagingProvider() = default;
    virtual core::Result<FileRestoreStagingHandle> OpenPrivateStagingDirectory(
        const storage::StorageLocation& target_location,
        int target_directory_fd,
        std::uint64_t target_mount_generation) = 0;
};

// Generic POSIX provider. Creates/opens a reserved mode-0700 child directory
// under the already-open target root. The target root must not be writable by
// group/other; same-UID privileged processes are part of the recovery TCB.
class PosixFileRestoreStagingProvider final : public IFileRestoreStagingProvider {
public:
    core::Result<FileRestoreStagingHandle> OpenPrivateStagingDirectory(
        const storage::StorageLocation& target_location,
        int target_directory_fd,
        std::uint64_t target_mount_generation) override;
};

enum class FileRestoreCheckpoint {
    kJournalCreated, kStageIdentityJournaled, kStageDurable, kPublished,
    kPublicationDurable, kFinalized, kJournalRetired,
};

// Deterministic interruption seam for host crash-consistency tests. Production
// callers leave this unset; a true result preserves state for startup recovery.
class IFileRestoreFaultInjector {
public:
    virtual ~IFileRestoreFaultInjector() = default;
    virtual bool InterruptAfter(FileRestoreCheckpoint checkpoint) noexcept = 0;
};

// POSIX restore implementation. It never overwrites an existing target:
// selected content is staged below a trusted directory FD and published with
// renameat2(RENAME_NOREPLACE). Unsupported atomic publication fails closed.
class PosixFileRestoreService final {
public:
    PosixFileRestoreService(
        storage::IStorageDirectoryProvider& directories,
        IFileRestoreStagingProvider& staging,
        storage::IStorageOpaqueTokenProvider& tokens,
        IFileBackupArchiveReader& archive,
        IBackupDigestProvider& digests,
        IFileRestoreApprovalGate& approvals,
        const IFileRestoreEnablementPolicy& enablement,
        FileRestoreLimits limits = {},
        IFileRestoreFaultInjector* fault_injector = nullptr);

    // Must be called for each mounted target before exposing restore capability.
    // Reconciles durable restore journals left by a prior recovery process.
    core::Result<bool> RecoverPendingTransactions(
        const std::string& backup_reference,
        const storage::StorageLocation& target_location,
        const std::string& target_reference,
        std::uint64_t expected_mount_generation);

    core::Result<std::string> Restore(
        const std::string& backup_reference,
        const storage::StorageLocation& target_location,
        const std::string& target_reference,
        std::uint64_t expected_mount_generation,
        const std::string& new_directory_name,
        const std::vector<std::string>& selected_paths,
        const std::string& authorization_reference);

private:
    storage::IStorageDirectoryProvider& directories_;
    IFileRestoreStagingProvider& staging_;
    storage::IStorageOpaqueTokenProvider& tokens_;
    IFileBackupArchiveReader& archive_;
    IBackupDigestProvider& digests_;
    IFileRestoreApprovalGate& approvals_;
    const IFileRestoreEnablementPolicy& enablement_;
    FileRestoreLimits limits_;
    IFileRestoreFaultInjector* fault_injector_{nullptr};
    std::mutex mutex_;
};

}  // namespace adamz::backup
