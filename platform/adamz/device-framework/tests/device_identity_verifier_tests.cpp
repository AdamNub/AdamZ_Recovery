#include <cassert>
#include <utility>
#include <vector>

#include "adamz/device/device_identity_verifier.h"

namespace {

class FakeTree final : public adamz::device::IDeviceTreeIdentitySource {
public:
    adamz::core::Result<adamz::device::DeviceTreeIdentityEvidence>
    ReadIdentityEvidence() override {
        if (fail) return adamz::core::Result<adamz::device::DeviceTreeIdentityEvidence>::Failure(
            {adamz::core::ErrorCode::kIoFailure, "tree read failed", "", false, false});
        return adamz::core::Result<adamz::device::DeviceTreeIdentityEvidence>::Success(value);
    }
    bool fail{false};
    adamz::device::DeviceTreeIdentityEvidence value{
        "Example Phone", {"vendor,board-x", "vendor,soc-y"}, "dt:fixture"};
};

class FakeBoot final : public adamz::device::IAndroidBootIdentitySource {
public:
    adamz::core::Result<adamz::device::AndroidBootIdentityEvidence>
    ReadBootIdentityEvidence() override {
        if (fail) return adamz::core::Result<adamz::device::AndroidBootIdentityEvidence>::Failure(
            {adamz::core::ErrorCode::kIoFailure, "boot read failed", "", false, false});
        return adamz::core::Result<adamz::device::AndroidBootIdentityEvidence>::Success(value);
    }
    bool fail{false};
    adamz::device::AndroidBootIdentityEvidence value{
        "Acme", "Example Phone", "boardx", "soc-x1", "bootprops:fixture"};
};

adamz::device::DeviceIdentityProfileRule Rule() {
    return {"vendor,board-x", "Example Phone", "Acme", "Example Phone",
            "boardx", "soc-x1", "Acme", "Example Phone", "boardx",
            "acme:boardx:soc-x1", "profile:boardx:v1"};
}

}  // namespace

int main() {
    using namespace adamz;
    FakeTree tree;
    FakeBoot boot;
    device::ProfileBoundDeviceIdentityVerifier verifier(tree, boot, {Rule()});

    auto result = verifier.QueryVerifiedIdentity();
    assert(result.ok());
    assert(result.value().verified);
    assert(result.value().codename == "boardx");
    assert(result.value().hardware_id == "acme:boardx:soc-x1");

    boot.value.hardware = "unexpected-hardware";
    assert(!verifier.QueryVerifiedIdentity().ok());
    boot.value.hardware = "soc-x1";

    tree.value.model = "Different model";
    assert(!verifier.QueryVerifiedIdentity().ok());
    tree.value.model = "Example Phone";

    tree.value.compatible = {"vendor,other-board"};
    assert(!verifier.QueryVerifiedIdentity().ok());
    tree.value.compatible = {"vendor,board-x", "vendor,soc-y"};

    boot.value.evidence_reference.clear();
    assert(!verifier.QueryVerifiedIdentity().ok());
    boot.value.evidence_reference = "bootprops:fixture";

    auto ambiguous = Rule();
    ambiguous.profile_reference = "profile:second";
    assert(!device::ProfileBoundDeviceIdentityVerifier(tree, boot, {Rule(), ambiguous})
                .QueryVerifiedIdentity().ok());

    auto incomplete = Rule();
    incomplete.codename.clear();
    assert(!device::ProfileBoundDeviceIdentityVerifier(tree, boot, {incomplete})
                .QueryVerifiedIdentity().ok());

    tree.fail = true;
    assert(!verifier.QueryVerifiedIdentity().ok());
    return 0;
}
