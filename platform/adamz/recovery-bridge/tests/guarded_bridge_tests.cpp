#include "adamz/recovery/guarded_bridge.h"

#include <cassert>

using namespace adamz;

class FakeBridge final : public recovery::IRecoveryBridge {
public:
    int submissions{0};
    std::vector<recovery::PartitionInfo> partitions{{"boot", 64 * 1024 * 1024, "raw", false, false, "catalog-boot"}};
    core::Result<recovery::DeviceIdentity> QueryIdentity() override {
        return core::Result<recovery::DeviceIdentity>::Success(
            {"Realme", "RMX3085", "nashc", "RMX3085", true});
    }
    core::Result<std::vector<recovery::PartitionInfo>> QueryPartitions() override {
        return core::Result<std::vector<recovery::PartitionInfo>>::Success(partitions);
    }
    core::Result<recovery::PreflightEvidence> Preflight(
        const std::string&, const std::string&) override {
        return core::Result<recovery::PreflightEvidence>::Success(
            {true, "identity-1", "target-1", "capability-1", {}, {}});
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
            {"op-1", 1, 1, "inspection", recovery::OperationOutcome::kSucceeded, ""});
    }
    core::Result<bool> RequestCancellation(const core::OperationId&) override {
        return core::Result<bool>::Success(true);
    }
    core::Result<bool> VerifyOperation(const core::OperationId&) override {
        return core::Result<bool>::Success(true);
    }
};

int main() {
    FakeBridge platform;
    recovery::GuardedRecoveryBridge bridge(platform);

    auto identity = bridge.QueryIdentity();
    assert(identity.ok() && identity.value().verified);
    auto partitions = bridge.QueryPartitions();
    assert(partitions.ok() && partitions.value().size() == 1);

    auto preflight = bridge.Preflight("inspect", "boot");
    assert(preflight.ok() && preflight.value().passed);
    assert(!bridge.Preflight("wipe", "boot").ok());
    assert(!bridge.Preflight("inspect", "../boot").ok());
    assert(!bridge.Preflight("inspect", "vendor_boot").ok());

    // An earlier successful preflight does not make an absent target valid at submit time.
    auto read = bridge.SubmitApprovedOperation("inspect", "boot", "fp-1", "");
    assert(read.ok() && read.value().accepted);
    assert(platform.submissions == 1);

    assert(!bridge.SubmitApprovedOperation("wipe", "boot", "fp-2", "grant").ok());
    assert(!bridge.SubmitApprovedOperation("flash", "boot", "fp-3", "grant").ok());
    assert(!bridge.SubmitApprovedOperation("inspect", "vendor_boot", "fp-4", "").ok());
    assert(platform.submissions == 1);

    // A catalog change between preflight and submission is rechecked at submit.
    platform.partitions = {{"system", 4096, "ext4", false, false, "catalog-system"}};
    assert(!bridge.SubmitApprovedOperation("inspect", "boot", "fp-5", "").ok());
    assert(platform.submissions == 1);
    return 0;
}
