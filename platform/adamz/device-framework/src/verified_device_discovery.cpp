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

    std::optional<VerifiedBootControlMetadata> verified_boot_control;
    if (verified_topology.value().scheme != SlotScheme::kNonA) {
        if (boot_control_source_ == nullptr) {
            return core::Result<VerifiedDeviceDiscovery>::Failure({
                core::ErrorCode::kPreconditionFailed,
                "A/B-like devices require an authenticated boot-control metadata source.",
                "verified-device-discovery", false, false});
        }
        auto boot_control = boot_control_discovery_.Discover(
            catalog.value(), verified_topology.value(),
            verified_mappings.value(), *boot_control_source_);
        if (!boot_control.ok()) {
            return core::Result<VerifiedDeviceDiscovery>::Failure(
                boot_control.error());
        }
        verified_boot_control = std::move(boot_control.value());
    }

    // Re-read without mutating the catalog. Any concurrent refresh invalidates
    // all evidence collected for the previous generation.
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
        std::move(verified_topology.value()),
        std::move(verified_boot_control)});
}

}  // namespace adamz::device
