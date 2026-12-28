#pragma once

#include <string>

#include "adamz/device/logical_metadata_decoder.h"
#include "adamz/device/profile_trust_store.h"

namespace adamz::device {

// Crash-safe POSIX file persistence. The directory must be opened and
// permissioned by trusted recovery startup code; this class never accepts a
// path and operates relative to that already-open directory descriptor.
class PosixProfileTrustStorePersistence final : public IProfileTrustStorePersistence {
public:
    PosixProfileTrustStorePersistence(int trusted_directory_fd,
                                      const ISha256Provider& sha256,
                                      std::string state_file = "profile-trust-v1.bin");
    core::Result<ProfileTrustStoreState> Load() override;
    core::Result<bool> Commit(std::uint64_t expected_sequence,
                              const ProfileTrustStoreState& next) override;

private:
    int directory_fd_;
    const ISha256Provider& sha256_;
    std::string state_file_;
};

}  // namespace adamz::device
