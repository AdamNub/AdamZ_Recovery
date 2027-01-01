#include "adamz/update/update_package_verifier.h"

#include <cstdlib>
#include <iostream>

using namespace adamz;
using namespace adamz::update;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

class FakeTrust final : public ICertificateTrustLookup {
public:
    SigningCertificateInfo cert{"rel-key-1", std::string(64, 'a'), 100, 1000, false};
    bool present{true};

    core::Result<SigningCertificateInfo> Lookup(const std::string& key_id) const override {
        if (!present || key_id != cert.key_id) {
            return core::Result<SigningCertificateInfo>::Failure(
                {core::ErrorCode::kTargetNotFound, "missing cert", "test", false, false});
        }
        return core::Result<SigningCertificateInfo>::Success(cert);
    }
};

UpdatePackageVerificationInput MakeInput() {
    UpdatePackageVerificationInput in;
    in.manifest = {"acme/device", "2.1.0", std::string(64, 'B'), 4096, "rel-key-1"};
    in.computed_sha256 = std::string(64, 'b');
    in.actual_size_bytes = 4096;
    in.signature_valid = true;
    in.expected_hardware_id = "acme/device";
    in.now_unix_seconds = 500;
    return in;
}

}  // namespace

int main() {
    FakeTrust trust;
    UpdatePackageVerifier verifier(trust);
    auto input = MakeInput();

    auto ok = verifier.Verify(input);
    Check(ok.ok() && ok.value().verified && !ok.value().installation_permitted,
          "valid package verified with installation still disabled");

    auto wrong_hw = input;
    wrong_hw.expected_hardware_id = "other/device";
    Check(!verifier.Verify(wrong_hw).ok(), "hardware mismatch rejected");

    auto bad_size = input;
    bad_size.actual_size_bytes = 1024;
    Check(!verifier.Verify(bad_size).ok(), "size mismatch rejected");

    auto bad_hash = input;
    bad_hash.computed_sha256 = std::string(64, 'd');
    Check(!verifier.Verify(bad_hash).ok(), "digest mismatch rejected");

    auto bad_sig = input;
    bad_sig.signature_valid = false;
    Check(!verifier.Verify(bad_sig).ok(), "invalid signature rejected");

    trust.cert.revoked = true;
    Check(!verifier.Verify(input).ok(), "revoked cert rejected");
    trust.cert.revoked = false;

    auto expired = input;
    expired.now_unix_seconds = 2000;
    Check(!verifier.Verify(expired).ok(), "expired cert rejected");

    trust.present = false;
    Check(!verifier.Verify(input).ok(), "untrusted cert rejected");

    std::cout << "All update package verifier tests passed\n";
    return 0;
}
