#include "adamz/device/capability_discovery.h"

#include <cstdlib>
#include <iostream>

using namespace adamz;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

class GoodAdapter final : public device::ICapabilityProbeAdapter {
public:
    std::string AdapterName() const override { return "generic-storage-probe"; }
    core::Result<std::vector<core::Capability>> Probe() override {
        return core::Result<std::vector<core::Capability>>::Success({
            {"storage.read", core::CapabilityStatus::kSupportedTested,
             "generic-storage-probe", "probe-ev-1", "", 100},
            {"power.reboot.system", core::CapabilityStatus::kSupportedUntested,
             "generic-storage-probe", "probe-ev-2", "pending hw test", 100},
        });
    }
};

class FailingAdapter final : public device::ICapabilityProbeAdapter {
public:
    std::string AdapterName() const override { return "optional-mtp-probe"; }
    core::Result<std::vector<core::Capability>> Probe() override {
        return core::Result<std::vector<core::Capability>>::Failure(
            {core::ErrorCode::kIoFailure, "gadget missing", "mtp", false, false});
    }
};

}  // namespace

int main() {
    core::CapabilityRegistry registry;
    device::DeviceCapabilityDiscovery discovery(registry);
    GoodAdapter good;
    FailingAdapter bad;

    Check(!discovery.AddAdapter(nullptr).ok(), "null adapter rejected");
    Check(discovery.AddAdapter(&good).ok(), "good adapter added");
    Check(!discovery.AddAdapter(&good).ok(), "duplicate adapter rejected");
    Check(discovery.AddAdapter(&bad).ok(), "failing adapter added");

    auto report = discovery.DiscoverAll();
    Check(report.adapters_queried == 2, "both adapters queried");
    Check(report.adapters_failed == 1 && report.failed_adapters[0] == "optional-mtp-probe",
          "failing adapter isolated and reported");
    Check(report.capabilities_registered == 2, "valid capabilities registered");
    Check(registry.IsUsable("storage.read", true), "tested capability usable");
    Check(!registry.IsUsable("power.reboot.system", true), "untested not usable when tested required");
    Check(registry.IsUsable("power.reboot.system", false), "untested usable when allowed");
    Check(!registry.IsUsable("unknown.cap", false), "unknown remains unusable");

    std::cout << "All capability discovery tests passed\n";
    return 0;
}
