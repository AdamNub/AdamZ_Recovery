#include "adamz/device/boringssl_sha256_provider.h"

#include <openssl/evp.h>

namespace adamz::device {

bool BoringSslSha256Provider::Digest(
    const std::uint8_t* data, std::size_t size,
    std::array<std::uint8_t, 32>* output) const {
    if (output == nullptr || (data == nullptr && size != 0)) {
        return false;
    }

    unsigned int digest_size = 0;
    const std::uint8_t empty_input = 0;
    const std::uint8_t* input = data == nullptr ? &empty_input : data;
    std::array<std::uint8_t, 32> digest{};

    const int ok = EVP_Digest(input, size, digest.data(), &digest_size,
                              EVP_sha256(), nullptr);
    if (ok != 1 || digest_size != digest.size()) {
        return false;
    }

    *output = digest;
    return true;
}

}  // namespace adamz::device
