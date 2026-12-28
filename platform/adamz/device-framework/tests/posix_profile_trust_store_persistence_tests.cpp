#include <array>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "adamz/device/posix_profile_trust_store_persistence.h"

class FakeSha final : public adamz::device::ISha256Provider {
public:
 bool Digest(const std::uint8_t* data,std::size_t size,std::array<std::uint8_t,32>* out) const override {
  out->fill(0); for(std::size_t i=0;i<size;++i)(*out)[i%32]^=data[i]; return true;
 }
};
static void P32(std::vector<std::uint8_t>& b,std::uint32_t v){for(int s=24;s>=0;s-=8)b.push_back(v>>s);}
static void P64(std::vector<std::uint8_t>& b,std::uint64_t v){for(int s=56;s>=0;s-=8)b.push_back(v>>s);}
static std::vector<std::uint8_t> Fixture(const adamz::device::ProfileTrustStoreState& s,const FakeSha& sha){
 std::vector<std::uint8_t>b={'A','Z','T','S'};P64(b,s.sequence);P32(b,s.keys.size());
 for(const auto&k:s.keys){b.push_back(k.key_id.size());b.insert(b.end(),k.key_id.begin(),k.key_id.end());b.insert(b.end(),k.ed25519_public_key.begin(),k.ed25519_public_key.end());b.push_back(k.revoked?1:0);}
 P32(b,s.permanently_revoked_key_ids.size());for(const auto&id:s.permanently_revoked_key_ids){b.push_back(id.size());b.insert(b.end(),id.begin(),id.end());}
 b.insert(b.end(),s.root_signature.begin(),s.root_signature.end());
 std::array<std::uint8_t,32>d{};assert(sha.Digest(b.data(),b.size(),&d));b.insert(b.end(),d.begin(),d.end());return b;
}
int main(){
 char path[]="/tmp/adamz-trust-XXXXXX"; char* dir=mkdtemp(path); assert(dir);
 assert(chmod(dir,0700)==0); int fd=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC); assert(fd>=0);
 FakeSha sha; adamz::device::ProfileTrustStoreState initial{1,{{"profile-key-1",std::vector<std::uint8_t>(32,0x11),false}},{},std::vector<std::uint8_t>(64,0x42)};
 auto bytes=Fixture(initial,sha); int seed=openat(fd,"profile-trust-v1.bin",O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600); assert(seed>=0);
 assert(write(seed,bytes.data(),bytes.size())==static_cast<ssize_t>(bytes.size())); assert(fsync(seed)==0); close(seed);
 adamz::device::PosixProfileTrustStorePersistence store(fd,sha);
 auto loaded=store.Load(); assert(loaded.ok()&&loaded.value().sequence==1);
 auto next=initial; next.sequence=2; next.keys.push_back({"profile-key-2",std::vector<std::uint8_t>(32,0x22),false}); next.root_signature=std::vector<std::uint8_t>(64,0x43);
 auto committed=store.Commit(1,next); assert(committed.ok()&&committed.value());
 auto reread=store.Load(); assert(reread.ok()&&reread.value().sequence==2&&reread.value().keys.size()==2);
 auto stale=store.Commit(1,next); assert(stale.ok()&&!stale.value());
 close(fd);
 unlink((std::string(dir)+"/profile-trust-v1.bin").c_str());
 unlink((std::string(dir)+"/.profile-trust-v1.lock").c_str());
 rmdir(dir);
 return 0;
}
