#include "adamz/device/boringssl_ed25519_verifier.h"

#include <openssl/evp.h>

namespace adamz::device {

bool BoringSslEd25519SignatureVerifier::Verify(
    const std::vector<std::uint8_t>& public_key,
    const std::vector<std::uint8_t>& message,
    const std::vector<std::uint8_t>& signature) const {
    if (public_key.size() != 32 || signature.size() != 64 || message.empty()) {
        return false;
    }

    EVP_PKEY* key = EVP_PKEY_new_raw_public_key(
        EVP_PKEY_ED25519, nullptr, public_key.data(), public_key.size());
    if (key == nullptr) return false;

    EVP_MD_CTX* context = EVP_MD_CTX_new();
    if (context == nullptr) {
        EVP_PKEY_free(key);
        return false;
    }

    const bool valid =
        EVP_DigestVerifyInit(context, nullptr, nullptr, nullptr, key) == 1 &&
        EVP_DigestVerify(context, signature.data(), signature.size(),
                         message.data(), message.size()) == 1;

    EVP_MD_CTX_free(context);
    EVP_PKEY_free(key);
    return valid;
}

}  // namespace adamz::device
