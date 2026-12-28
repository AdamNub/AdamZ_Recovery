#include "adamz/device/compatibility_assessment.h"

#include <algorithm>
#include <set>
#include <utility>

namespace adamz::device {
namespace {

core::Error Invalid(const std::string& message) {
    return {core::ErrorCode::kInvalidArgument, message,
            "device-compatibility-assessment", false, false};
}

void Add(DeviceCompatibilityAssessment& report, const char* id,
         CapabilityReadiness readiness, const std::string& reason,
         const std::string& evidence = {}) {
    report.capabilities.push_back({id, readiness, reason, evidence});
    if (readiness == CapabilityReadiness::kBlocked ||
        readiness == CapabilityReadiness::kUnknown) {
        report.blockers.push_back(std::string(id) + ": " + reason);
    }
}

}  // namespace

core::Result<DeviceCompatibilityAssessment>
DeviceCompatibilityAssessor::Assess(
    const VerifiedDeviceDiscovery& discovery) const {
    const auto& catalog = discovery.catalog;
    if (!catalog.identity.verified || catalog.identity.hardware_id.empty() ||
        catalog.generation == 0 || catalog.partitions.empty()) {
        return core::Result<DeviceCompatibilityAssessment>::Failure(
            Invalid("Assessment requires a non-empty verified discovery snapshot."));
    }
    if (discovery.topology.catalog_generation != catalog.generation ||
        discovery.topology.verification_evidence_reference.empty()) {
        return core::Result<DeviceCompatibilityAssessment>::Failure(
            Invalid("Slot topology is not bound to the discovery catalog generation."));
    }

    DeviceCompatibilityAssessment report;
    report.hardware_id = catalog.identity.hardware_id;
    report.catalog_generation = catalog.generation;
    report.identity_verified = true;

    Add(report, "device.identity", CapabilityReadiness::kReadyReadOnly,
        "Device identity is marked verified in this discovery snapshot.",
        "identity:" + catalog.identity.hardware_id);

    std::set<std::string> partition_names;
    for (const auto& partition : catalog.partitions) {
        if (partition.logical_name.empty() || partition.size_bytes == 0 ||
            !partition_names.insert(partition.logical_name).second) {
            return core::Result<DeviceCompatibilityAssessment>::Failure(
                Invalid("Catalog contains an empty, zero-sized, or duplicate partition."));
        }
    }
    Add(report, "partition.inventory", CapabilityReadiness::kReadyReadOnly,
        "Partition inventory is present and structurally consistent.",
        "catalog-generation:" + std::to_string(catalog.generation));

    std::set<std::string> mapped_names;
    bool mappings_valid = !discovery.mappings.empty();
    for (const auto& mapping : discovery.mappings) {
        if (mapping.logical_name.empty() ||
            !partition_names.count(mapping.logical_name) ||
            mapping.opaque_target_reference.empty() ||
            mapping.verification_evidence_reference.empty() ||
            mapping.catalog_generation != catalog.generation ||
            !mapped_names.insert(mapping.logical_name).second) {
            mappings_valid = false;
            break;
        }
        const auto partition = std::find_if(
            catalog.partitions.begin(), catalog.partitions.end(),
            [&](const recovery::PartitionInfo& item) {
                return item.logical_name == mapping.logical_name;
            });
        if (partition == catalog.partitions.end() ||
            partition->size_bytes != mapping.size_bytes) {
            mappings_valid = false;
            break;
        }
    }
    if (mappings_valid && mapped_names.size() == partition_names.size()) {
        Add(report, "partition.mapping.read_only",
            CapabilityReadiness::kReadyReadOnly,
            "Every catalog partition has one generation-matched verified opaque mapping.",
            "mapping-count:" + std::to_string(mapped_names.size()));
    } else {
        Add(report, "partition.mapping.read_only", CapabilityReadiness::kUnknown,
            "Mappings are incomplete, stale, duplicated, or inconsistent with the catalog.");
    }

    if (discovery.topology.scheme == SlotScheme::kNonA) {
        Add(report, "slot.topology.read_only", CapabilityReadiness::kReadyReadOnly,
            "A verified non-A/B topology is available.",
            discovery.topology.verification_evidence_reference);
        if (discovery.boot_control.has_value()) {
            return core::Result<DeviceCompatibilityAssessment>::Failure(
                Invalid("Non-A/B discovery must not carry boot-control metadata."));
        }
        Add(report, "boot_control.read_only", CapabilityReadiness::kUnsupported,
            "No boot-control record is expected for the verified non-A/B topology.");
    } else {
        Add(report, "slot.topology.read_only", CapabilityReadiness::kReadyReadOnly,
            "Verified slot topology and active slot are available.",
            discovery.topology.verification_evidence_reference);
        if (!discovery.boot_control.has_value()) {
            Add(report, "boot_control.read_only", CapabilityReadiness::kBlocked,
                "A/B-like topology has no verified boot-control metadata.");
        } else {
            const auto& boot = *discovery.boot_control;
            if (boot.hardware_id != catalog.identity.hardware_id ||
                boot.catalog_generation != catalog.generation ||
                boot.metadata.active_slot != discovery.topology.active_slot ||
                boot.metadata.slot_count != discovery.topology.available_slots.size() ||
                boot.evidence_reference.empty()) {
                return core::Result<DeviceCompatibilityAssessment>::Failure(
                    Invalid("Boot-control metadata is inconsistent with the discovery snapshot."));
            }
            Add(report, "boot_control.read_only", CapabilityReadiness::kReadyReadOnly,
                "Authenticated-profile-selected boot-control region parsed and matched the verified topology.",
                boot.evidence_reference);
        }
    }

    if (!discovery.topology.groups.empty()) {
        Add(report, "dynamic_partitions.inspect", CapabilityReadiness::kUnknown,
            "Dynamic group observations exist, but complete liblp metadata validation is not part of this assessment.",
            discovery.topology.verification_evidence_reference);
    } else {
        Add(report, "dynamic_partitions.inspect", CapabilityReadiness::kUnknown,
            "No verified dynamic-partition metadata result is attached to this discovery snapshot.");
    }

    Add(report, "filesystem.mount", CapabilityReadiness::kBlocked,
        "No production mount adapter and mount authorization path are qualified.");
    Add(report, "partition.write", CapabilityReadiness::kBlocked,
        "Read-only discovery does not establish safe write capability or user authorization.");
    Add(report, "partition.flash", CapabilityReadiness::kBlocked,
        "No production flashing adapter, target preflight or destructive-operation authorization is qualified.");
    Add(report, "partition.format", CapabilityReadiness::kBlocked,
        "Formatting remains disabled until filesystem, target and authorization gates are production-qualified.");

    report.destructive_operations_permitted = false;
    return core::Result<DeviceCompatibilityAssessment>::Success(std::move(report));
}

}  // namespace adamz::device
