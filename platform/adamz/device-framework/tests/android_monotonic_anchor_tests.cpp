#include <cassert>
#include <cstdint>

#include "adamz/device/android_monotonic_anchor.h"

namespace {
using namespace adamz::device;

class FakeSecureCounter final : public IAndroidSecureCounterService {
public:
    adamz::core::Result<std::uint64_t> ReadCounter() override {
        if (!available) {
            return adamz::core::Result<std::uint64_t>::Failure(
                {adamz::core::ErrorCode::kIoFailure, "secure service unavailable",
                 "fake-counter", false, false});
        }
        return adamz::core::Result<std::uint64_t>::Success(value);
    }

    adamz::core::Result<bool> CompareAndAdvance(std::uint64_t expected,
                                         std::uint64_t next) override {
        if (!available) {
            return adamz::core::Result<bool>::Failure(
                {adamz::core::ErrorCode::kIoFailure, "secure service unavailable",
                 "fake-counter", false, false});
        }
        if (value != expected || next <= expected) {
            return adamz::core::Result<bool>::Success(false);
        }
        value = next;
        return adamz::core::Result<bool>::Success(true);
    }

    std::uint64_t value{0};
    bool available{true};
};
}  // namespace

int main() {
    FakeSecureCounter service;
    AndroidRecoveryMonotonicAnchor anchor(service);

    auto initial = anchor.Read();
    assert(initial.ok() && initial.value() == 0);

    auto advanced = anchor.Advance(0, 7);
    assert(advanced.ok() && advanced.value());
    assert(anchor.Read().ok() && anchor.Read().value() == 7);

    auto stale = anchor.Advance(0, 8);
    assert(stale.ok() && !stale.value());

    auto non_monotonic = anchor.Advance(7, 7);
    assert(!non_monotonic.ok());

    service.available = false;
    assert(!anchor.Read().ok());
    assert(!anchor.Advance(7, 9).ok());
    return 0;
}
