#include "adamz/device/live_linux_device_discovery.h"

#include <cassert>
#include <string>

namespace {
using namespace adamz;
class NeverIdentity final : public device::IVerifiedDeviceIdentitySource {
public:
    core::Result<recovery::DeviceIdentity> QueryVerifiedIdentity() override {
        ++calls;
        return core::Result<recovery::DeviceIdentity>::Failure({
            core::ErrorCode::kPreconditionFailed, "identity must not be queried",
            "test", false, false});
    }
    int calls{0};
};
class NeverTopology final : public device::ISlotTopologyEvidenceSource {
public:
    core::Result<device::SlotTopologyEvidence> DiscoverTopology(
        const device::PartitionCatalogSnapshot&) override {
        ++calls;
        return core::Result<device::SlotTopologyEvidence>::Failure({
            core::ErrorCode::kPreconditionFailed, "topology must not be queried",
            "test", false, false});
    }
    int calls{0};
};
}  // namespace

int main() {
    NeverIdentity identity;
    NeverTopology topology;
    device::LiveLinuxDeviceDiscovery discovery(
        identity, topology, nullptr, "/adamz-test-sys-block-does-not-exist");
    auto result = discovery.Discover();
    assert(!result.ok());
    assert(identity.calls == 0);
    assert(topology.calls == 0);
    // Missing live kernel inventory must fail closed; the stack never falls
    // back to a cached profile or a previous discovery snapshot.
    return 0;
}
