#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::device {

struct SignedDeviceProfileBundle {
    std::string key_id;
    std::vector<std::uint8_t> canonical_payload;
    std::vector<std::uint8_t> signature;
};

struct TrustedProfileSigningKey {
    std::string key_id;
    std::vector<std::uint8_t> ed25519_public_key;
    bool revoked{false};
};

class IEd25519SignatureVerifier {
public:
    virtual ~IEd25519SignatureVerifier() = default;
    virtual bool Verify(const std::vector<std::uint8_t>& public_key,
                        const std::vector<std::uint8_t>& message,
                        const std::vector<std::uint8_t>& signature) const = 0;
};

// Only this verifier can create an authenticated payload. The payload remains
// opaque until a separately reviewed, strict decoder parses its schema.
class VerifiedDeviceProfilePayload {
public:
    const std::string& key_id() const { return key_id_; }
    const std::vector<std::uint8_t>& bytes() const { return payload_; }

private:
    friend class SignedDeviceProfileBundleVerifier;
    VerifiedDeviceProfilePayload(std::string key_id,
                                 std::vector<std::uint8_t> payload)
        : key_id_(std::move(key_id)), payload_(std::move(payload)) {}

    std::string key_id_;
    std::vector<std::uint8_t> payload_;
};

class SignedDeviceProfileBundleVerifier final {
public:
    SignedDeviceProfileBundleVerifier(
        const IEd25519SignatureVerifier& crypto,
        std::vector<TrustedProfileSigningKey> trusted_keys)
        : crypto_(crypto), trusted_keys_(std::move(trusted_keys)) {}

    core::Result<VerifiedDeviceProfilePayload> Verify(
        const SignedDeviceProfileBundle& bundle) const;

private:
    const IEd25519SignatureVerifier& crypto_;
    std::vector<TrustedProfileSigningKey> trusted_keys_;
};

}  // namespace adamz::device
