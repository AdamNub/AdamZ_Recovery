#pragma once

#include "adamz/device/signed_profile_bundle.h"

namespace adamz::device {

// Android recovery implementation backed by BoringSSL Ed25519.
class BoringSslEd25519SignatureVerifier final : public IEd25519SignatureVerifier {
public:
    bool Verify(const std::vector<std::uint8_t>& public_key,
                const std::vector<std::uint8_t>& message,
                const std::vector<std::uint8_t>& signature) const override;
};

}  // namespace adamz::device
