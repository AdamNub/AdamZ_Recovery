#include "adamz/update/update_preflight.h"

#include <cstdlib>
#include <iostream>

using namespace adamz;

namespace {
void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
class FakeVerifier final : public update::IUpdateSignatureVerifier {
public:
    update::UpdateSignatureEvidence evidence{true, std::string(64, 'b'), "release-key", "sig-proof"};
    core::Result<update::UpdateSignatureEvidence> Verify(
        const update::UpdateCandidate&) override {
        return core::Result<update::UpdateSignatureEvidence>::Success(evidence);
    }
};
update::UpdateDeviceSnapshot Device() {
    return {true, "acme/device", 11, "1.4.2"};
}
update::UpdateCandidate Candidate() {
    return {"opaque-update-package", "1.5.0", "acme/device",
            "release-key", std::string(64, 'b')};
}
}  // namespace

int main() {
    FakeVerifier verifier;
    update::UpdatePreflightValidator validator(verifier);
    auto device = Device();
    auto candidate = Candidate();

    auto valid = validator.Validate(device, candidate);
    Check(valid.ok(), "valid update preflight");
    Check(valid.value().rollback_check_passed, "newer version passes rollback check");
    Check(valid.value().user_approval_required, "manual approval remains mandatory");
    Check(!valid.value().installation_permitted, "preflight never enables installation");

    auto unverified = device;
    unverified.identity_verified = false;
    Check(!validator.Validate(unverified, candidate).ok(), "unverified identity rejected");

    auto wrong_family = Candidate();
    wrong_family.target_device_family = "other/device";
    Check(!validator.Validate(device, wrong_family).ok(), "wrong device family rejected");

    auto downgrade = Candidate();
    downgrade.version = "1.4.1";
    Check(!validator.Validate(device, downgrade).ok(), "downgrade rejected");

    auto same_version = Candidate();
    same_version.version = "1.4.2";
    Check(!validator.Validate(device, same_version).ok(), "same version rejected");

    auto malformed = Candidate();
    malformed.version = "1.5";
    Check(!validator.Validate(device, malformed).ok(), "malformed version rejected");
    malformed.version = "1.5.0.";
    Check(!validator.Validate(device, malformed).ok(), "trailing version separator rejected");

    verifier.evidence.valid = false;
    Check(!validator.Validate(device, candidate).ok(), "invalid signature rejected");
    verifier.evidence.valid = true;

    verifier.evidence.signed_digest = std::string(64, 'c');
    Check(!validator.Validate(device, candidate).ok(), "digest evidence mismatch rejected");
    verifier.evidence.signed_digest = candidate.digest;

    verifier.evidence.signer_key_id = "untrusted-key";
    Check(!validator.Validate(device, candidate).ok(), "signer mismatch rejected");
    verifier.evidence.signer_key_id = candidate.signing_key_id;

    verifier.evidence.evidence_reference.clear();
    Check(!validator.Validate(device, candidate).ok(), "missing evidence reference rejected");

    std::cout << "All update preflight tests passed\n";
    return 0;
}
