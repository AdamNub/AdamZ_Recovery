#include "adamz/device/profile_trust_store.h"

#include <algorithm>
#include <set>
#include <string>
#include <utility>

namespace adamz::device {
namespace {

core::Error TrustError(const std::string& message) {
    return {core::ErrorCode::kIntegrityFailure, message,
            "profile-trust-store", false, false};
}

bool ValidId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (unsigned char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
    }
    return true;
}

std::vector<std::uint8_t> CanonicalUpdate(const SignedProfileTrustStoreUpdate& update) {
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
    out.push_back(static_cast<std::uint8_t>(update.permanently_revoked_key_ids.size() >> 8));
    out.push_back(static_cast<std::uint8_t>(update.permanently_revoked_key_ids.size()));
    for (const auto& id : update.permanently_revoked_key_ids) {
        out.push_back(static_cast<std::uint8_t>(id.size()));
        out.insert(out.end(), id.begin(), id.end());
    }
    return out;
}

}  // namespace

ProfileTrustStore::ProfileTrustStore(
    const IEd25519SignatureVerifier& crypto,
    std::vector<std::uint8_t> pinned_root_public_key,
    IProfileTrustStorePersistence& persistence,
    IMonotonicSequenceAnchor& sequence_anchor)
    : crypto_(crypto), root_public_key_(std::move(pinned_root_public_key)),
      persistence_(persistence), sequence_anchor_(sequence_anchor) {}

core::Result<ProfileTrustStoreState> ProfileTrustStore::Load() {
    if (root_public_key_.size() != 32) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Pinned trust-store root key is unavailable or malformed"));
    }
    auto loaded = persistence_.Load();
    if (!loaded.ok()) return loaded;
    const auto& state = loaded.value();
    if (state.sequence == 0 || state.keys.empty() || state.keys.size() > 256 ||
        state.permanently_revoked_key_ids.size() > 4096 || state.root_signature.size() != 64) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Persisted trust-store state is incomplete or outside limits"));
    }
    std::set<std::string> ids;
    std::set<std::vector<std::uint8_t>> public_keys;
    std::set<std::string> revoked(state.permanently_revoked_key_ids.begin(),
                                  state.permanently_revoked_key_ids.end());
    if (revoked.size() != state.permanently_revoked_key_ids.size() ||
        !std::is_sorted(state.permanently_revoked_key_ids.begin(),
                        state.permanently_revoked_key_ids.end())) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Persisted revocation history is duplicate or non-canonical"));
    }
    for (const auto& id : revoked) {
        if (!ValidId(id)) return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Persisted revocation history contains an invalid key ID"));
    }
    for (const auto& key : state.keys) {
        if (!ValidId(key.key_id) || key.ed25519_public_key.size() != 32 ||
            !ids.insert(key.key_id).second ||
            !public_keys.insert(key.ed25519_public_key).second ||
            (revoked.count(key.key_id) != 0) != key.revoked) {
            return core::Result<ProfileTrustStoreState>::Failure(
                TrustError("Persisted trusted-key set is malformed or revives a revoked key"));
        }
    }
    SignedProfileTrustStoreUpdate authenticated{state.sequence, state.keys,
        state.permanently_revoked_key_ids, state.root_signature};
    if (!crypto_.Verify(root_public_key_, CanonicalUpdate(authenticated), state.root_signature)) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Persisted trust-store root signature verification failed"));
    }
    auto anchored = sequence_anchor_.Read();
    if (!anchored.ok()) return core::Result<ProfileTrustStoreState>::Failure(anchored.error());
    if (anchored.value() > state.sequence) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Persisted trust-store snapshot is older than the hardware sequence anchor"));
    }
    if (anchored.value() < state.sequence) {
        // Recover a crash after durable snapshot commit but before anchor advance.
        auto advanced = sequence_anchor_.Advance(anchored.value(), state.sequence);
        if (!advanced.ok()) return core::Result<ProfileTrustStoreState>::Failure(advanced.error());
        if (!advanced.value()) {
            return core::Result<ProfileTrustStoreState>::Failure(
                TrustError("Could not reconcile the hardware sequence anchor"));
        }
    }
    return loaded;
}

core::Result<ProfileTrustStoreState> ProfileTrustStore::Apply(
    const SignedProfileTrustStoreUpdate& update) {
    constexpr std::size_t kMaxKeys = 256;
    if (root_public_key_.size() != 32 || update.sequence == 0 ||
        update.keys.empty() || update.keys.size() > kMaxKeys ||
        update.permanently_revoked_key_ids.size() > 4096 || update.root_signature.size() != 64) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Trust-store update envelope is malformed"));
    }
    auto current = Load();
    if (!current.ok()) return current;
    if (update.sequence <= current.value().sequence) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Trust-store rollback or replay rejected"));
    }

    std::set<std::string> ids;
    std::set<std::vector<std::uint8_t>> public_keys;
    std::set<std::string> revoked(update.permanently_revoked_key_ids.begin(),
                                  update.permanently_revoked_key_ids.end());
    if (revoked.size() != update.permanently_revoked_key_ids.size() ||
        !std::is_sorted(update.permanently_revoked_key_ids.begin(),
                        update.permanently_revoked_key_ids.end())) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Update revocation history is duplicate or non-canonical"));
    }
    for (const auto& id : revoked) {
        if (!ValidId(id)) {
            return core::Result<ProfileTrustStoreState>::Failure(
                TrustError("Update revocation history contains an invalid key ID"));
        }
    }
    for (const auto& old_id : current.value().permanently_revoked_key_ids) {
        if (!revoked.count(old_id)) {
            return core::Result<ProfileTrustStoreState>::Failure(
                TrustError("Update attempts to remove permanent revocation history"));
        }
    }
    for (const auto& key : update.keys) {
        if (!ValidId(key.key_id) || key.ed25519_public_key.size() != 32 ||
            !ids.insert(key.key_id).second ||
            !public_keys.insert(key.ed25519_public_key).second) {
            return core::Result<ProfileTrustStoreState>::Failure(
                TrustError("Update contains malformed, duplicate, or resurrected keys"));
        }
        if (key.revoked != (revoked.count(key.key_id) != 0)) {
            return core::Result<ProfileTrustStoreState>::Failure(
                TrustError("Key revocation flag conflicts with signed revocation history"));
        }
    }
    // A previously trusted key may not silently disappear. It must remain
    // present or be explicitly added to the permanent revocation history.
    for (const auto& previous : current.value().keys) {
        const bool retained = ids.count(previous.key_id) != 0;
        if (!retained && revoked.count(previous.key_id) == 0) {
            return core::Result<ProfileTrustStoreState>::Failure(
                TrustError("Update removes a trusted key without permanent revocation"));
        }
    }
    if (revoked.size() > 4096) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Revocation history exceeds the supported limit"));
    }

    const auto signed_bytes = CanonicalUpdate(update);
    if (!crypto_.Verify(root_public_key_, signed_bytes, update.root_signature)) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Trust-store root signature verification failed"));
    }

    ProfileTrustStoreState next{update.sequence, update.keys,
        std::vector<std::string>(revoked.begin(), revoked.end()), update.root_signature};
    auto committed = persistence_.Commit(current.value().sequence, next);
    if (!committed.ok()) {
        return core::Result<ProfileTrustStoreState>::Failure(committed.error());
    }
    if (!committed.value()) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Concurrent trust-store update; reload and retry"));
    }
    auto anchored = sequence_anchor_.Advance(current.value().sequence, next.sequence);
    if (!anchored.ok()) return core::Result<ProfileTrustStoreState>::Failure(anchored.error());
    if (!anchored.value()) {
        return core::Result<ProfileTrustStoreState>::Failure(
            TrustError("Monotonic sequence anchor rejected the trust-store update"));
    }
    return core::Result<ProfileTrustStoreState>::Success(std::move(next));
}

}  // namespace adamz::device
