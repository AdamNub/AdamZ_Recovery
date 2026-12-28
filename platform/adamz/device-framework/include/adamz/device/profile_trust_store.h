#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/signed_profile_bundle.h"

namespace adamz::device {

struct SignedProfileTrustStoreUpdate {
    std::uint64_t sequence{0};
    std::vector<TrustedProfileSigningKey> keys;
    std::vector<std::string> permanently_revoked_key_ids;
    std::vector<std::uint8_t> root_signature;
};

struct ProfileTrustStoreState {
    std::uint64_t sequence{0};
    std::vector<TrustedProfileSigningKey> keys;
    std::vector<std::string> permanently_revoked_key_ids;
    // Signature over sequence, complete key set, and complete revocation history.
    std::vector<std::uint8_t> root_signature;
};

class IProfileTrustStorePersistence {
public:
    virtual ~IProfileTrustStorePersistence() = default;
    virtual core::Result<ProfileTrustStoreState> Load() = 0;
    // Must atomically compare expected_sequence and replace the state.
    virtual core::Result<bool> Commit(std::uint64_t expected_sequence,
                                      const ProfileTrustStoreState& next) = 0;
};

// Must be backed by rollback-resistant hardware or an equally protected
// platform primitive. Implementations must provide atomic compare-and-advance.
class IMonotonicSequenceAnchor {
public:
    virtual ~IMonotonicSequenceAnchor() = default;
    virtual core::Result<std::uint64_t> Read() = 0;
    virtual core::Result<bool> Advance(std::uint64_t expected,
                                       std::uint64_t next) = 0;
};

class ProfileTrustStore final {
public:
    ProfileTrustStore(const IEd25519SignatureVerifier& crypto,
                      std::vector<std::uint8_t> pinned_root_public_key,
                      IProfileTrustStorePersistence& persistence,
                      IMonotonicSequenceAnchor& sequence_anchor);

    core::Result<ProfileTrustStoreState> Load();
    core::Result<ProfileTrustStoreState> Apply(
        const SignedProfileTrustStoreUpdate& update);

private:
    const IEd25519SignatureVerifier& crypto_;
    std::vector<std::uint8_t> root_public_key_;
    IProfileTrustStorePersistence& persistence_;
    IMonotonicSequenceAnchor& sequence_anchor_;
};

}  // namespace adamz::device
