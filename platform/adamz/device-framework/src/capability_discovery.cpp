#include "adamz/device/capability_discovery.h"

#include <algorithm>

namespace adamz::device {

DeviceCapabilityDiscovery::DeviceCapabilityDiscovery(core::CapabilityRegistry& registry)
    : registry_(registry) {}

core::Result<bool> DeviceCapabilityDiscovery::AddAdapter(ICapabilityProbeAdapter* adapter) {
    if (!adapter || adapter->AdapterName().empty()) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kInvalidArgument, "Invalid capability probe adapter",
             "capability-discovery", false, false});
    }
    const std::string name = adapter->AdapterName();
    const bool duplicate = std::any_of(
        adapters_.begin(), adapters_.end(),
        [&name](ICapabilityProbeAdapter* a) { return a->AdapterName() == name; });
    if (duplicate) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kPreconditionFailed, "Duplicate capability probe adapter",
             "capability-discovery", false, false});
    }
    adapters_.push_back(adapter);
    return core::Result<bool>::Success(true);
}

CapabilityDiscoveryReport DeviceCapabilityDiscovery::DiscoverAll() {
    CapabilityDiscoveryReport report;
    for (ICapabilityProbeAdapter* adapter : adapters_) {
        ++report.adapters_queried;
        auto probed = adapter->Probe();
        if (!probed.ok()) {
            ++report.adapters_failed;
            report.failed_adapters.push_back(adapter->AdapterName());
            continue;
        }
        for (auto& capability : probed.value()) {
            if (registry_.Register(std::move(capability)).ok()) {
                ++report.capabilities_registered;
            }
        }
    }
    return report;
}

}  // namespace adamz::device
