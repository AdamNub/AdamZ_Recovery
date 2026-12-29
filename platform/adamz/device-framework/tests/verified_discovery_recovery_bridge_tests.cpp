#include <cassert>
#include <string>
#include <vector>

#include "adamz/device/verified_discovery_recovery_bridge.h"

namespace {
using namespace adamz;

class PartitionProvider final : public device::IPartitionDiscoveryProvider {
public:
    core::Result<device::PartitionDiscoveryEvidence> Discover() override {
        return core::Result<device::PartitionDiscoveryEvidence>::Success(
            {identity, partitions, "snapshot:test"});
    }
    recovery::DeviceIdentity identity{"Maker", "Product", "device", "hw-1", true};
    std::vector<recovery::PartitionInfo> partitions{
        {"boot", 4096, "raw", false, false, "catalog-boot"}};
};

class MappingSource final : public device::IPartitionMappingEvidenceSource {
public:
    core::Result<std::vector<device::PartitionMappingEvidence>> ReadMappings(
        const device::PartitionCatalogSnapshot& catalog) override {
        std::vector<device::PartitionMappingEvidence> result;
        for (const auto& partition : catalog.partitions) {
            result.push_back({partition.logical_name, catalog.identity.hardware_id,
                "opaque:" + partition.logical_name, partition.size_bytes,
                catalog.generation, "probe:" + partition.logical_name});
        }
        return core::Result<std::vector<device::PartitionMappingEvidence>>::Success(result);
    }
};

class TopologySource final : public device::ISlotTopologyEvidenceSource {
public:
    core::Result<device::SlotTopologyEvidence> DiscoverTopology(
        const device::PartitionCatalogSnapshot& catalog) override {
        device::SlotTopologyEvidence evidence;
        evidence.hardware_id = catalog.identity.hardware_id;
        evidence.catalog_generation = catalog.generation;
        evidence.scheme = device::SlotScheme::kNonA;
        evidence.probe_evidence_reference = "topology:test";
        return core::Result<device::SlotTopologyEvidence>::Success(evidence);
    }
};

class PlatformBridge final : public recovery::IRecoveryBridge {
public:
    int submissions{0};
    recovery::DeviceIdentity identity{"Maker", "Product", "device", "hw-1", true};
    std::vector<recovery::PartitionInfo> partitions{
        {"boot", 4096, "raw", false, false, "catalog-boot"}};

    core::Result<recovery::DeviceIdentity> QueryIdentity() override {
        return core::Result<recovery::DeviceIdentity>::Success(identity);
    }
    core::Result<std::vector<recovery::PartitionInfo>> QueryPartitions() override {
        return core::Result<std::vector<recovery::PartitionInfo>>::Success(partitions);
    }
    core::Result<recovery::PreflightEvidence> Preflight(
        const std::string&, const std::string&) override {
        return core::Result<recovery::PreflightEvidence>::Success(
            {true, "identity-ref", "target-ref", "capability-ref", {}, {}});
    }
    core::Result<recovery::BridgeResult> SubmitApprovedOperation(
        const std::string&, const std::string&, const std::string&,
        const std::string&) override {
        ++submissions;
        return core::Result<recovery::BridgeResult>::Success({true, "op-1", "diag-1"});
    }
    core::Result<recovery::OperationProgress> QueryProgress(
        const core::OperationId&) override {
        return core::Result<recovery::OperationProgress>::Success(
            {"op-1", 1, 1, "inspect", recovery::OperationOutcome::kSucceeded, ""});
    }
    core::Result<bool> RequestCancellation(const core::OperationId&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<bool> VerifyOperation(const core::OperationId&) override {
        return core::Result<bool>::Success(true);
    }
};
}  // namespace

int main() {
    device::PartitionCatalog catalog;
    PartitionProvider provider;
    device::PartitionDiscoveryService partitions(provider, catalog);
    MappingSource mappings;
    TopologySource topology;
    device::VerifiedDeviceDiscoveryService discovery(partitions, mappings, topology);
    PlatformBridge platform;
    device::VerifiedDiscoveryRecoveryBridge bridge(platform, discovery);

    auto identity = bridge.QueryIdentity();
    assert(identity.ok() && identity.value().hardware_id == "hw-1");
    auto listed = bridge.QueryPartitions();
    assert(listed.ok() && listed.value().size() == 1);
    assert(bridge.Preflight("inspect", "boot").ok());

    auto submitted = bridge.SubmitApprovedOperation("inspect", "boot", "fp-1", "");
    assert(submitted.ok() && submitted.value().accepted);
    assert(platform.submissions == 1);

    // A live platform identity mismatch blocks before native preflight/submit.
    platform.identity.hardware_id = "different-hardware";
    assert(!bridge.Preflight("inspect", "boot").ok());
    assert(!bridge.SubmitApprovedOperation("inspect", "boot", "fp-2", "").ok());
    assert(platform.submissions == 1);
    platform.identity.hardware_id = "hw-1";

    // A target missing from a freshly refreshed catalog is denied.
    provider.partitions = {{"system", 8192, "ext4", false, false, "catalog-system"}};
    assert(!bridge.Preflight("inspect", "boot").ok());
    assert(!bridge.SubmitApprovedOperation("inspect", "boot", "fp-3", "").ok());
    assert(platform.submissions == 1);

    // A platform catalog that no longer matches discovery is denied.
    provider.partitions = {{"boot", 4096, "raw", false, false, "catalog-boot"}};
    platform.partitions = {{"boot", 2048, "raw", false, false, "catalog-boot"}};
    assert(!bridge.SubmitApprovedOperation("inspect", "boot", "fp-4", "").ok());
    assert(platform.submissions == 1);
    return 0;
}
