#include "adamz/device/device_inspection.h"

#include <utility>

namespace adamz::device {

core::Result<DeviceInspectionReport> DeviceInspectionService::Inspect() {
    auto discovered = discovery_.Discover();
    if (!discovered.ok()) {
        return core::Result<DeviceInspectionReport>::Failure(discovered.error());
    }

    auto assessment = assessor_.Assess(discovered.value());
    if (!assessment.ok()) {
        return core::Result<DeviceInspectionReport>::Failure(assessment.error());
    }

    const auto& catalog = discovered.value().catalog;
    if (assessment.value().hardware_id != catalog.identity.hardware_id ||
        assessment.value().catalog_generation != catalog.generation ||
        !assessment.value().identity_verified ||
        assessment.value().destructive_operations_permitted) {
        return core::Result<DeviceInspectionReport>::Failure({
            core::ErrorCode::kPreconditionFailed,
            "Inspection assessment does not match the verified discovery snapshot.",
            "device-inspection", false, false});
    }

    DeviceInspectionReport report;
    report.manufacturer = catalog.identity.manufacturer;
    report.product = catalog.identity.product;
    report.codename = catalog.identity.codename;
    report.hardware_id = catalog.identity.hardware_id;
    report.identity_verified = catalog.identity.verified;
    report.catalog_generation = catalog.generation;
    report.slot_scheme = discovered.value().topology.scheme;
    report.active_slot = discovered.value().topology.active_slot;
    report.available_slots = discovered.value().topology.available_slots;
    report.compatibility = std::move(assessment.value());

    report.partitions.reserve(catalog.partitions.size());
    for (const auto& partition : catalog.partitions) {
        report.partitions.push_back({
            partition.logical_name,
            partition.size_bytes,
            partition.filesystem,
            partition.mountable,
            partition.writable});
    }

    return core::Result<DeviceInspectionReport>::Success(std::move(report));
}

}  // namespace adamz::device
