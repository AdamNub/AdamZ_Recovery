#include "adamz/device/android_monotonic_anchor.h"

#include <utility>

namespace adamz::device {
namespace {

core::Error InvalidCounterResult(const char* message) {
    return {core::ErrorCode::kIntegrityFailure, message,
            "android-monotonic-anchor", false, false};
}

}  // namespace

AndroidRecoveryMonotonicAnchor::AndroidRecoveryMonotonicAnchor(
    IAndroidSecureCounterService& service)
    : service_(service) {}

core::Result<std::uint64_t> AndroidRecoveryMonotonicAnchor::Read() {
    auto result = service_.ReadCounter();
    if (!result.ok()) {
        return core::Result<std::uint64_t>::Failure(result.error());
    }
    // Zero is permitted only as the secure service's initial, unprovisioned
    // value. The trust-store policy decides whether that state is acceptable.
    return core::Result<std::uint64_t>::Success(result.value());
}

core::Result<bool> AndroidRecoveryMonotonicAnchor::Advance(
    std::uint64_t expected, std::uint64_t next) {
    if (next <= expected) {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kInvalidArgument,
             "Monotonic counter must advance to a strictly greater value",
             "android-monotonic-anchor", false, false});
    }

    auto result = service_.CompareAndAdvance(expected, next);
    if (!result.ok()) {
        return core::Result<bool>::Failure(result.error());
    }
    // false is a legitimate compare-and-swap conflict; callers must not
    // reinterpret it as success or retry with an unverified expected value.
    return core::Result<bool>::Success(result.value());
}

}  // namespace adamz::device
