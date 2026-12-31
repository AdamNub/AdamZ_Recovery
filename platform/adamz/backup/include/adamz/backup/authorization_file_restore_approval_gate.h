#pragma once

#include "adamz/backup/posix_file_restore_service.h"
#include "adamz/security/authorization.h"

namespace adamz::backup {

// Bridges the generic file-restore operation to the recovery's trusted,
// one-time local-presence authorization registry. The UI/device boundary must
// register the grant only after trusted user-presence verification.
class AuthorizationFileRestoreApprovalGate final : public IFileRestoreApprovalGate {
public:
    AuthorizationFileRestoreApprovalGate(
        security::AuthorizationRegistry& authorizations,
        IBackupDigestProvider& digests)
        : authorizations_(authorizations), digests_(digests) {}

    // UI uses this exact scope when registering a trusted, one-time approval.
    // It must set expires_at_monotonic_seconds to a short, policy-approved expiry.
    core::Result<security::ApprovalScope> BuildApprovalScope(
        const std::string& backup_reference,
        const std::string& manifest_digest,
        const std::string& target_reference,
        std::uint64_t target_mount_generation,
        const std::string& new_directory_name,
        const std::vector<std::string>& selected_paths);

    core::Result<bool> ConsumeRestoreApproval(
        const std::string& authorization_reference,
        const std::string& backup_reference,
        const std::string& manifest_digest,
        const std::string& target_reference,
        std::uint64_t target_mount_generation,
        const std::string& new_directory_name,
        const std::vector<std::string>& selected_paths) override;

private:
    security::AuthorizationRegistry& authorizations_;
    IBackupDigestProvider& digests_;
};

}  // namespace adamz::backup
