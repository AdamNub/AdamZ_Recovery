#include <cassert>
#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/signed_profile_bundle.h"

namespace {

std::vector<std::uint8_t> SignedMessage() {
    const std::string domain = "ADAMZ_DEVICE_PROFILE_V1";
    const std::string key_id = "adamz-root-2026";
    std::vector<std::uint8_t> message(domain.begin(), domain.end());
    message.push_back(0);
    message.push_back(0);
    message.push_back(static_cast<std::uint8_t>(key_id.size()));
    message.insert(message.end(), key_id.begin(), key_id.end());
    message.insert(message.end(), {0x41, 0x44, 0x5a});
    return message;
}

class FakeEd25519 final : public adamz::device::IEd25519SignatureVerifier {
public:
    bool Verify(const std::vector<std::uint8_t>& key,
                const std::vector<std::uint8_t>& message,
                const std::vector<std::uint8_t>& signature) const override {
        return key == expected_key && message == SignedMessage() &&
               signature == expected_signature;
    }
    std::vector<std::uint8_t> expected_key = std::vector<std::uint8_t>(32, 0x11);
    std::vector<std::uint8_t> expected_signature = std::vector<std::uint8_t>(64, 0x22);
};

adamz::device::TrustedProfileSigningKey TrustedKey() {
    return {"adamz-root-2026", std::vector<std::uint8_t>(32, 0x11), false};
}

adamz::device::SignedDeviceProfileBundle Bundle() {
    return {"adamz-root-2026", {0x41, 0x44, 0x5a},
            std::vector<std::uint8_t>(64, 0x22)};
}

}  // namespace

int main() {
    using namespace adamz::device;
    FakeEd25519 crypto;
    SignedDeviceProfileBundleVerifier verifier(crypto, {TrustedKey()});

    auto valid = verifier.Verify(Bundle());
    assert(valid.ok());
    assert(valid.value().key_id() == "adamz-root-2026");
    assert(valid.value().bytes() == std::vector<std::uint8_t>({0x41, 0x44, 0x5a}));

    auto tampered = Bundle();
    tampered.canonical_payload[0] ^= 0x01;
    assert(!verifier.Verify(tampered).ok());

    auto wrong_signature = Bundle();
    wrong_signature.signature[0] ^= 0x01;
    assert(!verifier.Verify(wrong_signature).ok());

    auto unknown_key = Bundle();
    unknown_key.key_id = "untrusted";
    assert(!verifier.Verify(unknown_key).ok());

    auto revoked = TrustedKey();
    revoked.revoked = true;
    assert(!SignedDeviceProfileBundleVerifier(crypto, {revoked})
                .Verify(Bundle()).ok());

    auto malformed = Bundle();
    malformed.signature.pop_back();
    assert(!verifier.Verify(malformed).ok());

    auto oversized = Bundle();
    oversized.canonical_payload.resize(1024 * 1024 + 1);
    assert(!verifier.Verify(oversized).ok());

    auto duplicate = TrustedKey();
    assert(!SignedDeviceProfileBundleVerifier(crypto, {TrustedKey(), duplicate})
                .Verify(Bundle()).ok());
    return 0;
}
