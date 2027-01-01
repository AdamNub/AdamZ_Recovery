#pragma once

#include <string>
#include <vector>

#include "adamz/core/capability_registry.h"

namespace adamz::device {

// Generic device-capability discovery adapter.
// Implementations inspect hardware/platform interfaces without hardcoding
// any device-specific assumptions into the recovery core.
class ICapabilityProbeAdapter {
public:
    virtual ~ICapabilityProbeAdapter() = default;
    virtual std::string AdapterName() const = 0;
    virtual core::Result<std::vector<core::Capability>> Probe() = 0;
};

struct CapabilityDiscoveryReport {
    std::size_t adapters_queried{0};
    std::size_t adapters_failed{0};
    std::size_t capabilities_registered{0};
    std::vector<std::string> failed_adapters;
};

// Orchestrates generic capability probe adapters and populates CapabilityRegistry.
// Adapter failures are isolated and reported rather than crashing discovery.
class DeviceCapabilityDiscovery final {
public:
    explicit DeviceCapabilityDiscovery(core::CapabilityRegistry& registry);

    core::Result<bool> AddAdapter(ICapabilityProbeAdapter* adapter);
    CapabilityDiscoveryReport DiscoverAll();

private:
    core::CapabilityRegistry& registry_;
    std::vector<ICapabilityProbeAdapter*> adapters_;
};

}  // namespace adamz::device
