#include "adamz/device/signed_profile_bundle.h"

#include <set>
#include <utility>

namespace adamz::device {
namespace {

core::Error BundleError(const std::string& message) {
    return {core::ErrorCode::kPreconditionFailed, message,
            "signed-device-profile", false, false};
}

bool ValidKeyId(const std::string& value) {
    if (value.empty() || value.size() > 64) return false;
    for (unsigned char ch : value) {
        if (!((ch >= 'a' && ch <= 'z') ||
              (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-')) {
            return false;
        }
    }
    return true;
}

}  // namespace

core::Result<VerifiedDeviceProfilePayload>
SignedDeviceProfileBundleVerifier::Verify(
    const SignedDeviceProfileBundle& bundle) const {
    constexpr std::size_t kMaxPayloadBytes = 1024 * 1024;
    constexpr std::size_t kEd25519PublicKeyBytes = 32;
    constexpr std::size_t kEd25519SignatureBytes = 64;

    if (!ValidKeyId(bundle.key_id) || bundle.canonical_payload.empty() ||
        bundle.canonical_payload.size() > kMaxPayloadBytes ||
        bundle.signature.size() != kEd25519SignatureBytes) {
        return core::Result<VerifiedDeviceProfilePayload>::Failure(
            BundleError("Profile bundle envelope is malformed or exceeds limits"));
    }

    if (trusted_keys_.empty() || trusted_keys_.size() > 256) {
        return core::Result<VerifiedDeviceProfilePayload>::Failure(
            BundleError("Trusted profile signing-key set is empty or oversized"));
    }

    const TrustedProfileSigningKey* matched = nullptr;
    std::set<std::string> seen_ids;
    for (const auto& key : trusted_keys_) {
        if (!ValidKeyId(key.key_id) ||
            key.ed25519_public_key.size() != kEd25519PublicKeyBytes ||
            !seen_ids.insert(key.key_id).second) {
            return core::Result<VerifiedDeviceProfilePayload>::Failure(
                BundleError("Trusted profile signing-key set is malformed or ambiguous"));
        }
        if (key.key_id == bundle.key_id) matched = &key;
    }

    if (matched == nullptr || matched->revoked) {
        return core::Result<VerifiedDeviceProfilePayload>::Failure(
            BundleError("Profile signing key is unknown or revoked"));
    }

    if (!crypto_.Verify(matched->ed25519_public_key,
                        bundle.canonical_payload, bundle.signature)) {
        return core::Result<VerifiedDeviceProfilePayload>::Failure(
            BundleError("Device profile signature verification failed"));
    }

    return core::Result<VerifiedDeviceProfilePayload>::Success(
        VerifiedDeviceProfilePayload(bundle.key_id, bundle.canonical_payload));
}

}  // namespace adamz::device
