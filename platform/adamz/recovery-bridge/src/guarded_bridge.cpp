#include "adamz/recovery/guarded_bridge.h"

#include <algorithm>
#include <set>

namespace adamz::recovery {
namespace {
core::Error Denied(const char* message) {
    return {core::ErrorCode::kPolicyDenied, message, "", false, false};
}
bool SafeToken(const std::string& value, std::size_t maximum) {
    if (value.empty() || value.size() > maximum) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}
bool ReadOnlyOperation(const std::string& operation) {
    return operation == "inspect" || operation == "get_status" ||
           operation == "list_files" || operation == "read_file" ||
           operation == "download_log";
}
bool ContainsTarget(const std::vector<PartitionInfo>& partitions,
                    const std::string& logical_target) {
    return std::any_of(partitions.begin(), partitions.end(),
        [&](const PartitionInfo& partition) {
            return partition.logical_name == logical_target;
        });
}
}  // namespace

core::Result<DeviceIdentity> GuardedRecoveryBridge::QueryIdentity() {
    auto result = platform_.QueryIdentity();
    if (!result.ok()) return result;
    const auto& id = result.value();
    if (!id.verified || !SafeToken(id.codename, 96) ||
        !SafeToken(id.hardware_id, 128)) {
        return core::Result<DeviceIdentity>::Failure(
            {core::ErrorCode::kDeviceIdentityMismatch,
             "Platform bridge returned incomplete or unverified identity.", "", false, false});
    }
    return result;
}

core::Result<std::vector<PartitionInfo>> GuardedRecoveryBridge::QueryPartitions() {
    auto result = platform_.QueryPartitions();
    if (!result.ok()) return result;
    std::set<std::string> names;
    for (const auto& partition : result.value()) {
        if (!SafeToken(partition.logical_name, 128) ||
            partition.size_bytes == 0 ||
            !SafeToken(partition.evidence_reference, 192) ||
            !names.insert(partition.logical_name).second) {
            return core::Result<std::vector<PartitionInfo>>::Failure(
                {core::ErrorCode::kIntegrityFailure,
                 "Partition catalog contains invalid logical metadata.", "", false, false});
        }
    }
    return result;
}

core::Result<PreflightEvidence> GuardedRecoveryBridge::Preflight(
    const std::string& operation_type, const std::string& logical_target) {
    if (!ReadOnlyOperation(operation_type) || !SafeToken(logical_target, 128)) {
        return core::Result<PreflightEvidence>::Failure(
            Denied("Guarded bridge permits only reviewed read-only preflight."));
    }
    auto catalog = QueryPartitions();
    if (!catalog.ok()) return core::Result<PreflightEvidence>::Failure(catalog.error());
    if (!ContainsTarget(catalog.value(), logical_target)) {
        return core::Result<PreflightEvidence>::Failure(
            Denied("Preflight target is not present in the verified partition catalog."));
    }
    auto result = platform_.Preflight(operation_type, logical_target);
    if (!result.ok()) return result;
    const auto& evidence = result.value();
    if (!evidence.passed || !evidence.blockers.empty() ||
        !SafeToken(evidence.device_identity_reference, 192) ||
        !SafeToken(evidence.target_reference, 192) ||
        !SafeToken(evidence.capability_reference, 192)) {
        return core::Result<PreflightEvidence>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "Platform bridge preflight evidence is incomplete or blocked.", "", false, false});
    }
    return result;
}

core::Result<BridgeResult> GuardedRecoveryBridge::SubmitApprovedOperation(
    const std::string& operation_type, const std::string& logical_target,
    const std::string& parameters_fingerprint,
    const std::string& authorization_reference) {
    if (!ReadOnlyOperation(operation_type) || !SafeToken(logical_target, 128) ||
        !SafeToken(parameters_fingerprint, 192) ||
        (!authorization_reference.empty() && !SafeToken(authorization_reference, 128))) {
        return core::Result<BridgeResult>::Failure(
            Denied("Guarded bridge rejected a mutating or malformed operation."));
    }
    // Submission must independently re-check target membership. A successful
    // earlier preflight is not a reusable authorization for a changed catalog.
    auto catalog = QueryPartitions();
    if (!catalog.ok()) return core::Result<BridgeResult>::Failure(catalog.error());
    if (!ContainsTarget(catalog.value(), logical_target)) {
        return core::Result<BridgeResult>::Failure(
            Denied("Submission target is not present in the current verified partition catalog."));
    }
    return platform_.SubmitApprovedOperation(operation_type, logical_target,
                                             parameters_fingerprint,
                                             authorization_reference);
}

core::Result<OperationProgress> GuardedRecoveryBridge::QueryProgress(
    const core::OperationId& operation_id) {
    if (!SafeToken(operation_id, 128))
        return core::Result<OperationProgress>::Failure(Denied("Invalid operation identifier."));
    return platform_.QueryProgress(operation_id);
}
core::Result<bool> GuardedRecoveryBridge::RequestCancellation(
    const core::OperationId& operation_id) {
    if (!SafeToken(operation_id, 128))
        return core::Result<bool>::Failure(Denied("Invalid operation identifier."));
    return platform_.RequestCancellation(operation_id);
}
core::Result<bool> GuardedRecoveryBridge::VerifyOperation(
    const core::OperationId& operation_id) {
    if (!SafeToken(operation_id, 128))
        return core::Result<bool>::Failure(Denied("Invalid operation identifier."));
    return platform_.VerifyOperation(operation_id);
}

}  // namespace adamz::recovery
