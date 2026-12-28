#include "adamz/device/verified_device_discovery.h"

#include <utility>

namespace adamz::device {

core::Result<VerifiedDeviceDiscovery> VerifiedDeviceDiscoveryService::Discover() {
    auto catalog = partitions_.Refresh();
    if (!catalog.ok()) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(catalog.error());
    }

    if (!catalog.value().identity.verified ||
        catalog.value().identity.hardware_id.empty() ||
        catalog.value().generation == 0) {
        return core::Result<VerifiedDeviceDiscovery>::Failure({
            core::ErrorCode::kPreconditionFailed,
            "Partition discovery did not produce a verified device identity.",
            "verified-device-discovery", false, false});
    }

    auto raw_mappings = mappings_.ReadMappings(catalog.value());
    if (!raw_mappings.ok()) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(raw_mappings.error());
    }
    auto verified_mappings =
        mapping_verifier_.Verify(catalog.value(), raw_mappings.value());
    if (!verified_mappings.ok()) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(
            verified_mappings.error());
    }

    auto raw_topology = topology_.DiscoverTopology(catalog.value());
    if (!raw_topology.ok()) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(raw_topology.error());
    }
    auto verified_topology =
        topology_verifier_.Verify(catalog.value(), raw_topology.value());
    if (!verified_topology.ok()) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(
            verified_topology.error());
    }

    // Re-read the catalog before publishing. If another refresh replaced it
    // while mapping/topology probes ran, this result is stale and must fail.
    auto current = partitions_.Snapshot();
    if (!current.ok()) {
        return core::Result<VerifiedDeviceDiscovery>::Failure(current.error());
    }
    if (current.value().generation != catalog.value().generation ||
        current.value().identity.hardware_id != catalog.value().identity.hardware_id) {
        return core::Result<VerifiedDeviceDiscovery>::Failure({
            core::ErrorCode::kPreconditionFailed,
            "Device catalog changed during discovery; retry from a fresh snapshot.",
            "verified-device-discovery", false, false});
    }

    return core::Result<VerifiedDeviceDiscovery>::Success({
        std::move(catalog.value()),
        std::move(verified_mappings.value()),
        std::move(verified_topology.value())});
}

}  // namespace adamz::device
