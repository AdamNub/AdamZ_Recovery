#include <cassert>
#include <cstdint>
#include <string>
#include <vector>

#include "adamz/device/profile_trust_store.h"

namespace {

std::vector<std::uint8_t> Canonical(const adamz::device::SignedProfileTrustStoreUpdate& update) {
    std::vector<std::uint8_t> out;
    const std::string domain = "ADAMZ_PROFILE_TRUST_STORE_V1";
    out.insert(out.end(), domain.begin(), domain.end());
    out.push_back(0);
    for (int shift = 56; shift >= 0; shift -= 8)
        out.push_back(static_cast<std::uint8_t>(update.sequence >> shift));
    out.push_back(static_cast<std::uint8_t>(update.keys.size() >> 8));
    out.push_back(static_cast<std::uint8_t>(update.keys.size()));
    for (const auto& key : update.keys) {
        out.push_back(static_cast<std::uint8_t>(key.key_id.size()));
        out.insert(out.end(), key.key_id.begin(), key.key_id.end());
        out.insert(out.end(), key.ed25519_public_key.begin(), key.ed25519_public_key.end());
        out.push_back(key.revoked ? 1 : 0);
    }
    return out;
}

class FakeCrypto final : public adamz::device::IEd25519SignatureVerifier {
public:
    bool Verify(const std::vector<std::uint8_t>& key,
                const std::vector<std::uint8_t>& message,
                const std::vector<std::uint8_t>& signature) const override {
        return key == root && message == expected && signature == sig;
    }
    std::vector<std::uint8_t> root = std::vector<std::uint8_t>(32, 0x31);
    std::vector<std::uint8_t> expected;
    std::vector<std::uint8_t> sig = std::vector<std::uint8_t>(64, 0x42);
};

class MemoryPersistence final : public adamz::device::IProfileTrustStorePersistence {
public:
    adamz::core::Result<adamz::device::ProfileTrustStoreState> Load() override {
        if (!available) return adamz::core::Result<adamz::device::ProfileTrustStoreState>::Failure(
            {adamz::core::ErrorCode::kIoFailure, "unavailable", "test", false, false});
        return adamz::core::Result<adamz::device::ProfileTrustStoreState>::Success(state);
    }
    adamz::core::Result<bool> Commit(std::uint64_t expected,
                                    const adamz::device::ProfileTrustStoreState& next) override {
        if (!available) return adamz::core::Result<bool>::Failure(
            {adamz::core::ErrorCode::kIoFailure, "unavailable", "test", false, false});
        if (state.sequence != expected) return adamz::core::Result<bool>::Success(false);
        state = next;
        return adamz::core::Result<bool>::Success(true);
    }
    bool available{true};
    adamz::device::ProfileTrustStoreState state{
        1, {{"profile-key-1", std::vector<std::uint8_t>(32, 0x11), false}}, {}};
};

adamz::device::SignedProfileTrustStoreUpdate MakeUpdate(FakeCrypto* crypto,
                                                        std::uint64_t seq,
                                                        bool revoke = false) {
    adamz::device::SignedProfileTrustStoreUpdate update{
        seq,
        {{"profile-key-1", std::vector<std::uint8_t>(32, 0x11), false},
         {"profile-key-2", std::vector<std::uint8_t>(32, 0x22), revoke}},
        crypto->sig};
    crypto->expected = Canonical(update);
    return update;
}

}  // namespace

int main() {
    using namespace adamz::device;
    FakeCrypto crypto;
    MemoryPersistence persistence;
    ProfileTrustStore store(crypto, crypto.root, persistence);

    auto loaded = store.Load();
    assert(loaded.ok() && loaded.value().sequence == 1);

    auto update = MakeUpdate(&crypto, 2);
    auto applied = store.Apply(update);
    assert(applied.ok() && applied.value().sequence == 2);

    auto replay = store.Apply(update);
    assert(!replay.ok());

    auto bad_signature = MakeUpdate(&crypto, 3);
    bad_signature.root_signature[0] ^= 1;
    assert(!store.Apply(bad_signature).ok());

    auto revoke = MakeUpdate(&crypto, 3, true);
    auto revoked = store.Apply(revoke);
    assert(revoked.ok());
    auto resurrect = MakeUpdate(&crypto, 4, false);
    assert(!store.Apply(resurrect).ok());

    persistence.available = false;
    assert(!store.Load().ok());
    assert(!store.Apply(MakeUpdate(&crypto, 4)).ok());
    return 0;
}
