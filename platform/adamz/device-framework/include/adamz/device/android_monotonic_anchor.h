#pragma once

#include <cstdint>

#include "adamz/device/profile_trust_store.h"

namespace adamz::device {

// Implement this only with a platform service whose counter is protected
// against rollback and reset by the product's stated threat model. This is
// deliberately an injection boundary: no file, property, or partition
// implementation is provided by Adamz Recovery.
class IAndroidSecureCounterService {
public:
    virtual ~IAndroidSecureCounterService() = default;
    virtual core::Result<std::uint64_t> ReadCounter() = 0;
    // Must be atomic across callers and survive recovery reboot/reflash.
    virtual core::Result<bool> CompareAndAdvance(std::uint64_t expected,
                                                 std::uint64_t next) = 0;
};

// Thin adapter from the Android platform service to the trust-store contract.
// Constructing this adapter does not qualify the injected service; product
// integration must bind a reviewed, rollback-resistant implementation.
class AndroidRecoveryMonotonicAnchor final : public IMonotonicSequenceAnchor {
public:
    explicit AndroidRecoveryMonotonicAnchor(IAndroidSecureCounterService& service);

    core::Result<std::uint64_t> Read() override;
    core::Result<bool> Advance(std::uint64_t expected,
                               std::uint64_t next) override;

private:
    IAndroidSecureCounterService& service_;
};

}  // namespace adamz::device
