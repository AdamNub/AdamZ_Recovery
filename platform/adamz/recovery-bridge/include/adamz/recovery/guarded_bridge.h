#pragma once

#include "adamz/recovery/bridge.h"

namespace adamz::recovery {

// Security decorator for a concrete platform bridge. It validates every
// identity/catalog/preflight response and permits only the reviewed read-only
// operation allowlist. Mutating operations are rejected before delegation.
class GuardedRecoveryBridge final : public IRecoveryBridge {
public:
    explicit GuardedRecoveryBridge(IRecoveryBridge& platform) : platform_(platform) {}

    core::Result<DeviceIdentity> QueryIdentity() override;
    core::Result<std::vector<PartitionInfo>> QueryPartitions() override;
    core::Result<PreflightEvidence> Preflight(
        const std::string& operation_type,
        const std::string& logical_target) override;
    core::Result<BridgeResult> SubmitApprovedOperation(
        const std::string& operation_type,
        const std::string& logical_target,
        const std::string& parameters_fingerprint,
        const std::string& authorization_reference) override;
    core::Result<OperationProgress> QueryProgress(
        const core::OperationId& operation_id) override;
    core::Result<bool> RequestCancellation(
        const core::OperationId& operation_id) override;
    core::Result<bool> VerifyOperation(
        const core::OperationId& operation_id) override;

private:
    IRecoveryBridge& platform_;
};

}  // namespace adamz::recovery
