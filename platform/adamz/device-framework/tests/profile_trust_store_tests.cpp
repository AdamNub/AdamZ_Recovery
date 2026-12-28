#include <algorithm>
#include <cassert>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "adamz/device/profile_trust_store.h"

namespace {
using namespace adamz::device;
std::vector<std::uint8_t> Canonical(const SignedProfileTrustStoreUpdate& update) {
    std::vector<std::uint8_t> out;
    const std::string domain = "ADAMZ_PROFILE_TRUST_STORE_V1";
    out.insert(out.end(), domain.begin(), domain.end()); out.push_back(0);
    for (int shift=56;shift>=0;shift-=8) out.push_back(static_cast<std::uint8_t>(update.sequence>>shift));
    out.push_back(static_cast<std::uint8_t>(update.keys.size()>>8));
    out.push_back(static_cast<std::uint8_t>(update.keys.size()));
    for(const auto& key:update.keys) {
        out.push_back(static_cast<std::uint8_t>(key.key_id.size()));
        out.insert(out.end(),key.key_id.begin(),key.key_id.end());
        out.insert(out.end(),key.ed25519_public_key.begin(),key.ed25519_public_key.end());
        out.push_back(key.revoked?1:0);
    }
    out.push_back(static_cast<std::uint8_t>(update.permanently_revoked_key_ids.size()>>8));
    out.push_back(static_cast<std::uint8_t>(update.permanently_revoked_key_ids.size()));
    for(const auto& id:update.permanently_revoked_key_ids) {
        out.push_back(static_cast<std::uint8_t>(id.size()));
        out.insert(out.end(),id.begin(),id.end());
    }
    return out;
}
class FakeCrypto final : public IEd25519SignatureVerifier {
public:
 bool Verify(const std::vector<std::uint8_t>& key,const std::vector<std::uint8_t>& msg,
             const std::vector<std::uint8_t>& sig) const override {
  return key==root && sig==signature &&
      std::find(approved.begin(),approved.end(),msg)!=approved.end();
 }
 void Approve(const SignedProfileTrustStoreUpdate& update) { approved.push_back(Canonical(update)); }
 std::vector<std::uint8_t> root=std::vector<std::uint8_t>(32,0x31);
 std::vector<std::uint8_t> signature=std::vector<std::uint8_t>(64,0x42);
 std::vector<std::vector<std::uint8_t>> approved;
};
class FakeSequenceAnchor final : public IMonotonicSequenceAnchor {
public:
 adamz::core::Result<std::uint64_t> Read() override {
  if(!available)return adamz::core::Result<std::uint64_t>::Failure(
   {adamz::core::ErrorCode::kIoFailure,"anchor unavailable","test-anchor",false,false});
  return adamz::core::Result<std::uint64_t>::Success(sequence);
 }
 adamz::core::Result<bool> Advance(std::uint64_t expected,std::uint64_t next) override {
  if(!available)return adamz::core::Result<bool>::Failure(
   {adamz::core::ErrorCode::kIoFailure,"anchor unavailable","test-anchor",false,false});
  if(fail_next_advance){fail_next_advance=false;return adamz::core::Result<bool>::Success(false);}
  if(sequence!=expected || next<=expected)return adamz::core::Result<bool>::Success(false);
  sequence=next;return adamz::core::Result<bool>::Success(true);
 }
 std::uint64_t sequence{1};
 bool available{true};
 bool fail_next_advance{false};
};
class MemoryPersistence final : public IProfileTrustStorePersistence {
public:
 adamz::core::Result<ProfileTrustStoreState> Load() override {
  if(!available)return adamz::core::Result<ProfileTrustStoreState>::Failure(
   {adamz::core::ErrorCode::kIoFailure,"unavailable","test",false,false});
  return adamz::core::Result<ProfileTrustStoreState>::Success(state);
 }
 adamz::core::Result<bool> Commit(std::uint64_t expected,const ProfileTrustStoreState& next) override {
  if(!available)return adamz::core::Result<bool>::Failure(
   {adamz::core::ErrorCode::kIoFailure,"unavailable","test",false,false});
  if(state.sequence!=expected)return adamz::core::Result<bool>::Success(false);
  state=next;return adamz::core::Result<bool>::Success(true);
 }
 bool available{true};
 ProfileTrustStoreState state;
};
SignedProfileTrustStoreUpdate MakeUpdate(FakeCrypto* crypto,std::uint64_t seq,
                                         bool revoke_key2=false,
                                         std::vector<std::string> history={}) {
 SignedProfileTrustStoreUpdate u;
 u.sequence=seq;
 u.keys={{"profile-key-1",std::vector<std::uint8_t>(32,0x11),false},
         {"profile-key-2",std::vector<std::uint8_t>(32,0x22),revoke_key2}};
 u.permanently_revoked_key_ids=std::move(history);
 if(revoke_key2 && std::find(u.permanently_revoked_key_ids.begin(),
      u.permanently_revoked_key_ids.end(),"profile-key-2")==u.permanently_revoked_key_ids.end())
      u.permanently_revoked_key_ids.push_back("profile-key-2");
 u.root_signature=crypto->signature;crypto->Approve(u);return u;
}
} // namespace

int main(){
 FakeCrypto crypto;MemoryPersistence persistence;FakeSequenceAnchor anchor;
 SignedProfileTrustStoreUpdate initial{1,
  {{"profile-key-1",std::vector<std::uint8_t>(32,0x11),false}},
  {},crypto.signature};
 crypto.Approve(initial);
 persistence.state={1,initial.keys,{},crypto.signature};
 ProfileTrustStore store(crypto,crypto.root,persistence,anchor);
 auto loaded=store.Load();assert(loaded.ok()&&loaded.value().sequence==1);

 auto update=MakeUpdate(&crypto,2);
 auto applied=store.Apply(update);assert(applied.ok()&&applied.value().sequence==2);
 assert(anchor.sequence==2);
 // Simulate power loss after snapshot persistence but before counter advance.
 anchor.sequence=1;
 auto recovered=store.Load();assert(recovered.ok()&&anchor.sequence==2);
 auto replay=store.Apply(update);assert(!replay.ok());

 auto bad=MakeUpdate(&crypto,3);bad.root_signature[0]^=1;
 assert(!store.Apply(bad).ok());

 auto revoke=MakeUpdate(&crypto,3,true);
 auto revoked=store.Apply(revoke);assert(revoked.ok());
 assert(anchor.sequence==3);
 auto resurrect=MakeUpdate(&crypto,4,false,{"profile-key-2"});
 assert(!store.Apply(resurrect).ok());
 auto unsorted=MakeUpdate(&crypto,4,true,{"profile-key-2","profile-key-1"});
 assert(!store.Apply(unsorted).ok());

 // Tampering with persisted key bytes while retaining the old signature fails.
 persistence.state.keys[0].ed25519_public_key[0]^=1;
 assert(!store.Load().ok());
 persistence.state=revoked.value();
 anchor.sequence=4;
 assert(!store.Load().ok()); // Reject a signed snapshot older than the protected counter.
 anchor.sequence=3;
 // If the durable file commit succeeds but the protected counter is temporarily
 // unavailable, Apply fails closed and the next verified Load reconciles it.
 anchor.fail_next_advance=true;
 auto interrupted=MakeUpdate(&crypto,4,true,{"profile-key-2"});
 assert(!store.Apply(interrupted).ok());
 auto reconciled=store.Load();assert(reconciled.ok()&&anchor.sequence==4);
 persistence.available=false;
 assert(!store.Load().ok());
 return 0;
}
