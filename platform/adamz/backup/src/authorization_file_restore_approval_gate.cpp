#include "adamz/backup/authorization_file_restore_approval_gate.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace adamz::backup {
namespace {
void AppendU64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (unsigned int i = 0; i < 8; ++i)
        out.push_back(static_cast<std::uint8_t>(value >> (8U * i)));
}
void AppendString(std::vector<std::uint8_t>& out, const std::string& value) {
    AppendU64(out, static_cast<std::uint64_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}
bool IsDigest(const std::string& value) {
    return value.size() == 64 && std::all_of(
        value.begin(), value.end(), [](unsigned char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        });
}
core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "authorization-file-restore", false, false};
}
}  // namespace

core::Result<security::ApprovalScope>
AuthorizationFileRestoreApprovalGate::BuildApprovalScope(
    const std::string& backup_reference,
    const std::string& manifest_digest,
    const std::string& target_reference,
    std::uint64_t target_mount_generation,
    const std::string& new_directory_name,
    const std::vector<std::string>& selected_paths) {
    try {
    if (backup_reference.empty() || backup_reference.size() > 1024 ||
        !IsDigest(manifest_digest) || target_reference.empty() ||
        target_reference.size() > 1024 || target_mount_generation == 0 ||
        new_directory_name.empty() || new_directory_name.size() > 255 ||
        selected_paths.empty() || selected_paths.size() > 100000) {
        return core::Result<security::ApprovalScope>::Failure(
            Invalid("Exact backup, manifest, target, generation and selection are required."));
    }

    std::vector<std::uint8_t> parameters;
    std::size_t selection_bytes = 0;
    for (const auto& path : selected_paths) {
        if (path.empty() || path.size() > 4096 ||
            path.size() > 4U * 1024U * 1024U - selection_bytes) {
            return core::Result<security::ApprovalScope>::Failure(
                Invalid("Restore selection exceeds its encoded-size limit."));
        }
        selection_bytes += path.size();
    }

    parameters.insert(parameters.end(), {'A','D','A','M','Z','F','R','A'});
    AppendString(parameters, backup_reference);
    AppendString(parameters, manifest_digest);
    AppendU64(parameters, static_cast<std::uint64_t>(selected_paths.size()));
    for (const auto& path : selected_paths) AppendString(parameters, path);

    auto session = digests_.CreateSha256();
    if (!session.ok()) return core::Result<security::ApprovalScope>::Failure(session.error());
    if (!session.value()) return core::Result<security::ApprovalScope>::Failure(
        {core::ErrorCode::kInternalError, "Digest provider returned no session.",
         "authorization-file-restore", false, false});
    auto updated = session.value()->Update(parameters);
    if (!updated.ok()) return core::Result<security::ApprovalScope>::Failure(updated.error());
    if (!updated.value()) return core::Result<security::ApprovalScope>::Failure(
        {core::ErrorCode::kIntegrityFailure, "Restore approval fingerprint update failed.",
         "authorization-file-restore", false, false});
    auto fingerprint = session.value()->Finish();
    if (!fingerprint.ok()) return core::Result<security::ApprovalScope>::Failure(fingerprint.error());
    if (!IsDigest(fingerprint.value())) return core::Result<security::ApprovalScope>::Failure(
        {core::ErrorCode::kIntegrityFailure, "Restore approval fingerprint is malformed.",
         "authorization-file-restore", false, false});

    security::ApprovalScope scope;
    scope.caller_id = "adamz.file-restore";
    scope.operation_type = "file-folder-restore";
    scope.target = std::to_string(target_reference.size()) + ":" + target_reference +
                   ":" + std::to_string(target_mount_generation) + ":" +
                   std::to_string(new_directory_name.size()) + ":" + new_directory_name;
    scope.parameters_fingerprint = fingerprint.value();
    return core::Result<security::ApprovalScope>::Success(std::move(scope));
    } catch (...) {
        return core::Result<security::ApprovalScope>::Failure(
            {core::ErrorCode::kInternalError,
             "Unexpected failure while constructing the exact file-restore approval scope.",
             "authorization-file-restore", false, false});
    }
}

core::Result<bool> AuthorizationFileRestoreApprovalGate::ConsumeRestoreApproval(
    const std::string& authorization_reference,
    const std::string& backup_reference,
    const std::string& manifest_digest,
    const std::string& target_reference,
    std::uint64_t target_mount_generation,
    const std::string& new_directory_name,
    const std::vector<std::string>& selected_paths) {
    try {
    if (authorization_reference.empty() || authorization_reference.size() > 512) {
        return core::Result<bool>::Failure(
            Invalid("A bounded one-time authorization reference is required."));
    }
    auto scope = BuildApprovalScope(
        backup_reference, manifest_digest, target_reference,
        target_mount_generation, new_directory_name, selected_paths);
    if (!scope.ok()) return core::Result<bool>::Failure(scope.error());
    // The registry checks expiry on the stored grant; expiry is deliberately
    // not part of SameScope and must be set by the UI when registering it.
    return authorizations_.ConsumeApproval(authorization_reference, scope.value());
    } catch (...) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kInternalError,
             "Unexpected failure while consuming the exact file-restore approval.",
             "authorization-file-restore", false, false});
    }
}

}  // namespace adamz::backup
