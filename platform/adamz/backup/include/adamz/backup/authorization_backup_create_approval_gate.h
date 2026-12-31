#pragma once

#include "adamz/backup/streaming_backup_service.h"
#include "adamz/security/authorization.h"

namespace adamz::backup {

// Binds one-time trusted-presence approval to the exact partition backup request.
class AuthorizationBackupCreateApprovalGate final : public IBackupApprovalGate {
public:
    AuthorizationBackupCreateApprovalGate(security::AuthorizationRegistry& authorizations,
                                           IBackupDigestProvider& digests)
        : authorizations_(authorizations), digests_(digests) {}

    core::Result<security::ApprovalScope> BuildApprovalScope(
        const std::string& hardware_id, std::uint64_t catalog_generation,
        const std::vector<std::string>& partitions,
        const std::string& destination_reference);
    core::Result<bool> ConsumeCreateApproval(
        const std::string& authorization_reference, const std::string& hardware_id,
        std::uint64_t catalog_generation, const std::vector<std::string>& partitions,
        const std::string& destination_reference) override;

private:
    security::AuthorizationRegistry& authorizations_;
    IBackupDigestProvider& digests_;
};

}  // namespace adamz::backup
