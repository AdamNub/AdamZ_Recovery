#include "adamz/device/verified_discovery_recovery_bridge.h"

#include <algorithm>

namespace adamz::device {
namespace {
core::Error Denied(const char* message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "verified-discovery-bridge", false, false};
}
bool SameIdentity(const recovery::DeviceIdentity& a,
                  const recovery::DeviceIdentity& b) {
    return a.verified && b.verified && a.hardware_id == b.hardware_id &&
           a.codename == b.codename && a.product == b.product &&
           a.manufacturer == b.manufacturer;
}
bool SamePartitions(const std::vector<recovery::PartitionInfo>& a,
                    const std::vector<recovery::PartitionInfo>& b) {
    if (a.size() != b.size()) return false;
    for (const auto& expected : a) {
        const auto actual = std::find_if(b.begin(), b.end(),
            [&](const recovery::PartitionInfo& item) {
                return item.logical_name == expected.logical_name;
            });
        if (actual == b.end() || actual->size_bytes != expected.size_bytes ||
            actual->filesystem != expected.filesystem ||
            actual->mountable != expected.mountable ||
            actual->writable != expected.writable ||
            actual->evidence_reference != expected.evidence_reference) return false;
    }
    return true;
}
}  // namespace

core::Result<VerifiedDeviceDiscovery>
VerifiedDiscoveryRecoveryBridge::FreshDiscovery() {
    auto fresh = discovery_.Discover();
    if (!fresh.ok()) return fresh;
    const auto& snapshot = fresh.value();
    if (!snapshot.catalog.identity.verified || snapshot.catalog.generation == 0 ||
        snapshot.catalog.identity.hardware_id.empty() ||
        snapshot.topology.catalog_generation != snapshot.catalog.generation ||
        snapshot.mappings.empty() ||
        snapshot.mappings.size() > snapshot.catalog.partitions.size()) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(
            Denied("Fresh discovery returned incomplete or generation-mismatched evidence."));
    }

    auto platform_identity = guarded_.QueryIdentity();
    if (!platform_identity.ok())
        return core::Result<VerifiedDeviceDiscovery>::Failure(platform_identity.error());
    if (!SameIdentity(snapshot.catalog.identity, platform_identity.value())) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(
            {core::ErrorCode::kDeviceIdentityMismatch,
             "Live platform identity differs from verified discovery.", "", false, false});
    }

    auto platform_partitions = guarded_.QueryPartitions();
    if (!platform_partitions.ok())
        return core::Result<VerifiedDeviceDiscovery>::Failure(platform_partitions.error());
    if (!SamePartitions(snapshot.catalog.partitions, platform_partitions.value())) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(
            Denied("Live platform partition catalog differs from verified discovery."));
    }

    for (const auto& mapping : snapshot.mappings) {
        const auto partition = std::find_if(snapshot.catalog.partitions.begin(),
            snapshot.catalog.partitions.end(), [&](const recovery::PartitionInfo& item) {
                return item.logical_name == mapping.logical_name;
            });
        if (partition == snapshot.catalog.partitions.end() ||
            mapping.catalog_generation != snapshot.catalog.generation ||
            mapping.size_bytes != partition->size_bytes ||
            mapping.opaque_target_reference.empty() ||
            mapping.verification_evidence_reference.empty()) {
            return core::Result<VerifiedDeviceDiscovery>::Failure(
                Denied("Partition mapping is not bound to the current catalog generation."));
        }
    }
    return fresh;
}

core::Result<VerifiedDeviceDiscovery>
VerifiedDiscoveryRecoveryBridge::FreshDiscoveryForTarget(
    const std::string& logical_target) {
    auto fresh = FreshDiscovery();
    if (!fresh.ok()) return fresh;
    const auto& snapshot = fresh.value();
    const auto mapping = std::find_if(snapshot.mappings.begin(), snapshot.mappings.end(),
        [&](const VerifiedPartitionMapping& item) {
            return item.logical_name == logical_target &&
                   item.catalog_generation == snapshot.catalog.generation;
        });
    if (mapping == snapshot.mappings.end()) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(
            Denied("Requested target has no mapping in the current verified catalog."));
    }
    return fresh;
}

core::Result<recovery::DeviceIdentity>
VerifiedDiscoveryRecoveryBridge::QueryIdentity() {
    auto fresh = FreshDiscovery();
    if (!fresh.ok())
        return core::Result<recovery::DeviceIdentity>::Failure(fresh.error());
    return core::Result<recovery::DeviceIdentity>::Success(
        fresh.value().catalog.identity);
}

core::Result<std::vector<recovery::PartitionInfo>>
VerifiedDiscoveryRecoveryBridge::QueryPartitions() {
    auto fresh = FreshDiscovery();
    if (!fresh.ok())
        return core::Result<std::vector<recovery::PartitionInfo>>::Failure(fresh.error());
    return core::Result<std::vector<recovery::PartitionInfo>>::Success(
        fresh.value().catalog.partitions);
}

core::Result<recovery::PreflightEvidence>
VerifiedDiscoveryRecoveryBridge::Preflight(
    const std::string& operation_type, const std::string& logical_target) {
    auto fresh = FreshDiscoveryForTarget(logical_target);
    if (!fresh.ok())
        return core::Result<recovery::PreflightEvidence>::Failure(fresh.error());
    return guarded_.Preflight(operation_type, logical_target);
}

core::Result<recovery::BridgeResult>
VerifiedDiscoveryRecoveryBridge::SubmitApprovedOperation(
    const std::string& operation_type, const std::string& logical_target,
    const std::string& parameters_fingerprint,
    const std::string& authorization_reference) {
    auto fresh = FreshDiscoveryForTarget(logical_target);
    if (!fresh.ok())
        return core::Result<recovery::BridgeResult>::Failure(fresh.error());
    // The guarded bridge independently re-reads and validates the platform
    // catalog immediately before forwarding this read-only request.
    return guarded_.SubmitApprovedOperation(operation_type, logical_target,
        parameters_fingerprint, authorization_reference);
}

core::Result<recovery::OperationProgress>
VerifiedDiscoveryRecoveryBridge::QueryProgress(const core::OperationId& id) {
    return guarded_.QueryProgress(id);
}
core::Result<bool>
VerifiedDiscoveryRecoveryBridge::RequestCancellation(const core::OperationId& id) {
    return guarded_.RequestCancellation(id);
}
core::Result<bool>
VerifiedDiscoveryRecoveryBridge::VerifyOperation(const core::OperationId& id) {
    return guarded_.VerifyOperation(id);
}

}  // namespace adamz::device
