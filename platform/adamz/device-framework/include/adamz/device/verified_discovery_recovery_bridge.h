#pragma once

#include "adamz/device/verified_device_discovery.h"
#include "adamz/recovery/guarded_bridge.h"

namespace adamz::device {

// Adds a fresh, generation-bound verified discovery step in front of the
// fail-closed platform bridge. No operation is forwarded unless the live
// platform identity/catalog still agrees with the freshly verified snapshot.
class VerifiedDiscoveryRecoveryBridge final : public recovery::IRecoveryBridge {
public:
    VerifiedDiscoveryRecoveryBridge(
        recovery::IRecoveryBridge& platform,
        VerifiedDeviceDiscoveryService& discovery)
        : platform_(platform), guarded_(platform), discovery_(discovery) {}

    core::Result<recovery::DeviceIdentity> QueryIdentity() override;
    core::Result<std::vector<recovery::PartitionInfo>> QueryPartitions() override;
    core::Result<recovery::PreflightEvidence> Preflight(
        const std::string& operation_type, const std::string& logical_target) override;
    core::Result<recovery::BridgeResult> SubmitApprovedOperation(
        const std::string& operation_type, const std::string& logical_target,
        const std::string& parameters_fingerprint,
        const std::string& authorization_reference) override;
    core::Result<recovery::OperationProgress> QueryProgress(
        const core::OperationId& operation_id) override;
    core::Result<bool> RequestCancellation(
        const core::OperationId& operation_id) override;
    core::Result<bool> VerifyOperation(
        const core::OperationId& operation_id) override;

private:
    core::Result<VerifiedDeviceDiscovery> FreshDiscovery();
    core::Result<VerifiedDeviceDiscovery> FreshDiscoveryForTarget(
        const std::string& logical_target);

    recovery::IRecoveryBridge& platform_;
    recovery::GuardedRecoveryBridge guarded_;
    VerifiedDeviceDiscoveryService& discovery_;
};

}  // namespace adamz::device
