#include "adamz/device/partition_safety_guard.h"

namespace adamz::device {
namespace {
core::Error Denied(const std::string& message) {
    return core::Error{core::ErrorCode::kPreconditionFailed, message, "", false, false};
}
core::Error Invalid(const std::string& message) {
    return core::Error{core::ErrorCode::kInvalidArgument, message, "", false, false};
}
std::string OperationName(PartitionOperation operation) {
    switch (operation) {
        case PartitionOperation::kFlash: return "flash";
        case PartitionOperation::kWipe: return "wipe";
        case PartitionOperation::kFormat: return "format";
        case PartitionOperation::kRestore: return "restore";
    }
    return {};
}
}  // namespace

core::Result<PartitionSafetyPermit> PartitionSafetyGuard::Authorize(
    const PartitionCatalogSnapshot& catalog,
    const recovery::DeviceIdentity& freshly_queried_identity,
    const VerifiedPartitionMapping& mapping,
    const PartitionSafetyRequest& request,
    security::AuthorizationRegistry& authorizations) const {
    if (request.caller_id.empty() || request.logical_name.empty() ||
        request.parameters_fingerprint.empty() || request.approval_reference.empty() ||
        request.requested_bytes == 0 || request.now_unix_seconds == 0) {
        return core::Result<PartitionSafetyPermit>::Failure(
            Invalid("Caller, target, parameters, approval and bounded operation size are required."));
    }

    if (!catalog.identity.verified || !freshly_queried_identity.verified ||
        catalog.identity.hardware_id.empty() ||
        catalog.identity.hardware_id != freshly_queried_identity.hardware_id ||
        catalog.identity.codename != freshly_queried_identity.codename ||
        catalog.generation == 0) {
        return core::Result<PartitionSafetyPermit>::Failure(
            Denied("Fresh device identity does not match the verified catalog identity."));
    }

    if (mapping.logical_name != request.logical_name ||
        mapping.logical_name.empty() ||
        mapping.opaque_target_reference.empty() ||
        mapping.catalog_generation != catalog.generation ||
        mapping.size_bytes == 0 ||
        mapping.verification_evidence_reference.empty()) {
        return core::Result<PartitionSafetyPermit>::Failure(
            Denied("Partition mapping is missing, stale, or scoped to another target."));
    }

    const recovery::PartitionInfo* partition = nullptr;
    for (const auto& item : catalog.partitions) {
        if (item.logical_name == request.logical_name) {
            if (partition != nullptr) {
                return core::Result<PartitionSafetyPermit>::Failure(
                    Denied("Catalog contains an ambiguous logical partition."));
            }
            partition = &item;
        }
    }
    if (partition == nullptr || partition->size_bytes != mapping.size_bytes) {
        return core::Result<PartitionSafetyPermit>::Failure(
            Denied("Mapped partition is absent from the catalog or its size has changed."));
    }
    if (!partition->writable) {
        return core::Result<PartitionSafetyPermit>::Failure(
            Denied("Partition metadata does not establish write capability."));
    }
    if (request.requested_bytes > partition->size_bytes) {
        return core::Result<PartitionSafetyPermit>::Failure(
            Denied("Requested operation size exceeds the verified partition capacity."));
    }

    const std::string operation_name = OperationName(request.operation);
    if (operation_name.empty()) {
        return core::Result<PartitionSafetyPermit>::Failure(
            Invalid("Unknown partition operation."));
    }
    if (request.operation == PartitionOperation::kFormat && !partition->mountable) {
        return core::Result<PartitionSafetyPermit>::Failure(
            Denied("Formatting requires a partition declared mountable."));
    }

    security::ApprovalScope scope{
        request.caller_id, operation_name, request.logical_name,
        request.parameters_fingerprint, 0};
    auto approval = authorizations.ConsumeApproval(
        request.approval_reference, scope, request.now_unix_seconds);
    if (!approval.ok()) {
        return core::Result<PartitionSafetyPermit>::Failure(approval.error());
    }

    return core::Result<PartitionSafetyPermit>::Success(PartitionSafetyPermit{
        partition->logical_name, mapping.opaque_target_reference,
        partition->size_bytes, catalog.generation,
        mapping.verification_evidence_reference});
}

}  // namespace adamz::device
