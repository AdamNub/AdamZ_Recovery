#include "adamz/backup/authorization_backup_create_approval_gate.h"

#include <algorithm>
#include <set>
#include <utility>
#include <vector>

namespace adamz::backup {
namespace {
void AppendU64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (unsigned int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8U * i)));
}
void AppendString(std::vector<std::uint8_t>& out, const std::string& value) {
    AppendU64(out, static_cast<std::uint64_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}
bool ValidName(const std::string& value) {
    if (value.empty() || value.size() > 128 || value == "." || value == "..") return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}
bool ValidDigest(const std::string& value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}
core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message, "authorization-backup-create", false, false};
}
}  // namespace

core::Result<security::ApprovalScope> AuthorizationBackupCreateApprovalGate::BuildApprovalScope(
    const std::string& hardware_id, std::uint64_t catalog_generation,
    const std::vector<std::string>& partitions, const std::string& destination_reference) try {
    if (hardware_id.empty() || hardware_id.size() > 256 || catalog_generation == 0 ||
        partitions.empty() || partitions.size() > 256 || destination_reference.empty() ||
        destination_reference.size() > 512) {
        return core::Result<security::ApprovalScope>::Failure(
            Invalid("Verified device, generation, partition set and destination are required."));
    }
    std::set<std::string> unique;
    std::vector<std::uint8_t> encoded{'A','D','A','M','Z','B','C','R',1};
    AppendString(encoded, hardware_id);
    AppendU64(encoded, catalog_generation);
    AppendString(encoded, destination_reference);
    AppendU64(encoded, static_cast<std::uint64_t>(partitions.size()));
    for (const auto& name : partitions) {
        if (!ValidName(name) || !unique.insert(name).second)
            return core::Result<security::ApprovalScope>::Failure(Invalid("Backup selection contains an invalid or duplicate partition."));
        AppendString(encoded, name);
    }
    auto session = digests_.CreateSha256();
    if (!session.ok()) return core::Result<security::ApprovalScope>::Failure(session.error());
    if (!session.value()) return core::Result<security::ApprovalScope>::Failure(
        {core::ErrorCode::kInternalError, "Digest provider returned no session.", "authorization-backup-create", false, false});
    auto updated = session.value()->Update(encoded);
    if (!updated.ok()) return core::Result<security::ApprovalScope>::Failure(updated.error());
    if (!updated.value()) return core::Result<security::ApprovalScope>::Failure(
        {core::ErrorCode::kIntegrityFailure, "Backup approval fingerprint update failed.", "authorization-backup-create", false, false});
    auto fingerprint = session.value()->Finish();
    if (!fingerprint.ok()) return core::Result<security::ApprovalScope>::Failure(fingerprint.error());
    if (!ValidDigest(fingerprint.value())) return core::Result<security::ApprovalScope>::Failure(
        {core::ErrorCode::kIntegrityFailure, "Backup approval fingerprint is malformed.", "authorization-backup-create", false, false});
    security::ApprovalScope scope;
    scope.caller_id = "adamz.partition-backup";
    scope.operation_type = "partition-backup-create";
    scope.target = std::to_string(destination_reference.size()) + ":" + destination_reference;
    scope.parameters_fingerprint = fingerprint.value();
    return core::Result<security::ApprovalScope>::Success(std::move(scope));
} catch (...) {
    return core::Result<security::ApprovalScope>::Failure(
        {core::ErrorCode::kInternalError, "Approval scope construction failed unexpectedly.",
         "authorization-backup-create", false, false});
}

core::Result<bool> AuthorizationBackupCreateApprovalGate::ConsumeCreateApproval(
    const std::string& authorization_reference, const std::string& hardware_id,
    std::uint64_t catalog_generation, const std::vector<std::string>& partitions,
    const std::string& destination_reference) try {
    if (authorization_reference.empty() || authorization_reference.size() > 128)
        return core::Result<bool>::Failure(Invalid("A bounded one-time authorization reference is required."));
    auto scope = BuildApprovalScope(hardware_id, catalog_generation, partitions, destination_reference);
    if (!scope.ok()) return core::Result<bool>::Failure(scope.error());
    return authorizations_.ConsumeApproval(authorization_reference, scope.value());
} catch (...) {
    return core::Result<bool>::Failure(
        {core::ErrorCode::kInternalError, "Approval consumption failed unexpectedly.",
         "authorization-backup-create", false, false});
}

}  // namespace adamz::backup
