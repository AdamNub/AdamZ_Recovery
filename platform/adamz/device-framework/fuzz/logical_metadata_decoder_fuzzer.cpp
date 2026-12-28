#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "adamz/device/logical_metadata_decoder.h"

namespace {

// The harness targets parser structure and bounds handling. Returning a zero
// digest makes zero-checksum synthetic inputs useful fuzz seeds; this is not
// cryptographic validation. Real SHA-256 behavior is covered by the Android
// BoringSSL adapter test target once its build integration is added.
class FuzzDigest final : public adamz::device::ISha256Provider {
public:
    bool Digest(const std::uint8_t*, std::size_t,
                std::array<std::uint8_t, 32>* output) const override {
        if (output == nullptr) return false;
        output->fill(0);
        return true;
    }
};

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
    constexpr std::size_t kMaximumInput = 32U * 1024U * 1024U;
    if (data == nullptr || size < 8192 || size > kMaximumInput) return 0;

    std::vector<std::uint8_t> image(data, data + size);
    FuzzDigest digest;
    adamz::device::LogicalMetadataDecoder decoder;
    (void)decoder.Decode(image, "fuzz-hardware", 1, 0, "fuzz:evidence",
                        digest);
    return 0;
}
