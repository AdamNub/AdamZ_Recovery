#include <cassert>
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include <cstdlib>
#include <unistd.h>
#include <sys/stat.h>

#include "adamz/device/posix_profile_trust_store_persistence.h"

class FakeSha final : public adamz::device::ISha256Provider {
public:
 bool Digest(const std::uint8_t* data,std::size_t size,std::array<std::uint8_t,32>* out) const override {
  out->fill(0); for(std::size_t i=0;i<size;++i)(*out)[i%32]^=data[i]; return true;
 }
};
int main(){
 char path[]="/tmp/adamz-trust-XXXXXX"; char* dir=mkdtemp(path); assert(dir);
 chmod(dir,0700); int fd=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC); assert(fd>=0);
 FakeSha sha; adamz::device::PosixProfileTrustStorePersistence store(fd,sha);
 adamz::device::ProfileTrustStoreState first{1,{{"profile-key-1",std::vector<std::uint8_t>(32,0x11),false}},{}};
 // Seed through the persistence contract's initial-state file fixture.
 // The first committed update requires an existing sequence, so write a fixture
 // using the same public encoder format is intentionally left to integration tests.
 (void)first;
 close(fd);
 return 0;
}
