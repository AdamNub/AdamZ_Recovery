#pragma once
#include "adamz/device/logical_metadata_decoder.h"

namespace adamz::device {

// Android/BoringSSL-backed SHA-256 implementation for liblp metadata checksums.
// The implementation is deliberately isolated so host tests can inject a fake
// provider without requiring Android's crypto library.
class BoringSslSha256Provider final : public ISha256Provider {
public:
    bool Digest(const std::uint8_t* data, std::size_t size,
                std::array<std::uint8_t, 32>* output) const override;
};

}  // namespace adamz::device
