#include "adamz/device/posix_profile_trust_store_persistence.h"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace adamz::device {
namespace {
constexpr std::size_t kMaxFile = 512 * 1024;
constexpr std::uint32_t kMaxKeys = 256;
constexpr std::uint32_t kMaxRevoked = 4096;

core::Error IoError(const std::string& message) {
    return {core::ErrorCode::kIoFailure, message, "profile-trust-store-file", false, false};
}
core::Error IntegrityError(const std::string& message) {
    return {core::ErrorCode::kIntegrityFailure, message, "profile-trust-store-file", false, false};
}
void Put32(std::vector<std::uint8_t>* out, std::uint32_t v) {
    for (int s=24;s>=0;s-=8) out->push_back(static_cast<std::uint8_t>(v>>s));
}
void Put64(std::vector<std::uint8_t>* out, std::uint64_t v) {
    for (int s=56;s>=0;s-=8) out->push_back(static_cast<std::uint8_t>(v>>s));
}
bool Get32(const std::vector<std::uint8_t>& b, std::size_t* p, std::uint32_t* v) {
    if (*p > b.size() || b.size()-*p < 4) return false;
    *v=0; for(int i=0;i<4;++i) *v=(*v<<8)|b[(*p)++]; return true;
}
bool Get64(const std::vector<std::uint8_t>& b, std::size_t* p, std::uint64_t* v) {
    if (*p > b.size() || b.size()-*p < 8) return false;
    *v=0; for(int i=0;i<8;++i) *v=(*v<<8)|b[(*p)++]; return true;
}
bool ReadAll(int fd, std::vector<std::uint8_t>* out) {
    out->clear(); std::uint8_t buf[4096];
    for (;;) {
        ssize_t n=read(fd,buf,sizeof(buf));
        if(n==0) return true;
        if(n<0) { if(errno==EINTR) continue; return false; }
        if(out->size()+static_cast<std::size_t>(n)>kMaxFile) return false;
        out->insert(out->end(),buf,buf+n);
    }
}
bool WriteAll(int fd,const std::vector<std::uint8_t>& b) {
    std::size_t p=0;
    while(p<b.size()) {
        ssize_t n=write(fd,b.data()+p,b.size()-p);
        if(n<0) { if(errno==EINTR) continue; return false; }
        if(n==0) return false;
        p+=static_cast<std::size_t>(n);
    }
    return true;
}
class Lock {
public:
    explicit Lock(int fd):fd_(fd),ok_(fd>=0 && flock(fd,LOCK_EX)==0) {}
    ~Lock(){if(ok_) flock(fd_,LOCK_UN);}
    bool ok() const{return ok_;}
private:int fd_;bool ok_;
};
core::Result<ProfileTrustStoreState> ReadState(int dir,const std::string& name,
                                               const ISha256Provider& sha) {
    int fd=openat(dir,name.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0) return core::Result<ProfileTrustStoreState>::Failure(IoError("Trust-store file unavailable"));
    struct stat st{};
    if(fstat(fd,&st)!=0 || !S_ISREG(st.st_mode) || st.st_nlink!=1 ||
       st.st_uid != geteuid() || (st.st_mode & 0777) != 0600 || st.st_size<4+8+4+4+64+32 ||
       static_cast<std::uint64_t>(st.st_size)>kMaxFile) {
        close(fd); return core::Result<ProfileTrustStoreState>::Failure(
            IntegrityError("Trust-store file type, permissions, or size rejected"));
    }
    std::vector<std::uint8_t> b;
    bool read_ok=ReadAll(fd,&b); close(fd);
    if(!read_ok || b.size()<48) return core::Result<ProfileTrustStoreState>::Failure(
        IntegrityError("Trust-store file is truncated or oversized"));
    const std::size_t payload_size=b.size()-32;
    std::array<std::uint8_t,32> calculated{};
    if(!sha.Digest(b.data(),payload_size,&calculated) ||
       std::memcmp(calculated.data(),b.data()+payload_size,32)!=0)
        return core::Result<ProfileTrustStoreState>::Failure(
            IntegrityError("Trust-store checksum mismatch"));
    std::size_t p=0;
    if(b[p++]!='A'||b[p++]!='Z'||b[p++]!='T'||b[p++]!='S')
        return core::Result<ProfileTrustStoreState>::Failure(IntegrityError("Trust-store magic mismatch"));
    ProfileTrustStoreState state;
    std::uint32_t count=0, revoked_count=0;
    if(!Get64(b,&p,&state.sequence)||!Get32(b,&p,&count)||count==0||count>kMaxKeys)
        return core::Result<ProfileTrustStoreState>::Failure(IntegrityError("Trust-store header invalid"));
    for(std::uint32_t i=0;i<count;++i) {
        if(p>=payload_size) return core::Result<ProfileTrustStoreState>::Failure(IntegrityError("Truncated key record"));
        std::uint8_t len=b[p++];
        if(len==0||len>64||payload_size-p<len+33)
            return core::Result<ProfileTrustStoreState>::Failure(IntegrityError("Invalid key record length"));
        TrustedProfileSigningKey key;
        key.key_id.assign(reinterpret_cast<const char*>(b.data()+p),len);p+=len;
        key.ed25519_public_key.assign(b.begin()+p,b.begin()+p+32);p+=32;
        if(b[p]>1) return core::Result<ProfileTrustStoreState>::Failure(IntegrityError("Invalid revoked flag"));
        key.revoked=b[p++]!=0; state.keys.push_back(std::move(key));
    }
    if(!Get32(b,&p,&revoked_count)||revoked_count>kMaxRevoked)
        return core::Result<ProfileTrustStoreState>::Failure(IntegrityError("Revocation count invalid"));
    for(std::uint32_t i=0;i<revoked_count;++i) {
        if(p>=payload_size) return core::Result<ProfileTrustStoreState>::Failure(IntegrityError("Truncated revocation record"));
        std::uint8_t len=b[p++];
        if(len==0||len>64||payload_size-p<len)
            return core::Result<ProfileTrustStoreState>::Failure(IntegrityError("Invalid revocation record"));
        state.permanently_revoked_key_ids.emplace_back(reinterpret_cast<const char*>(b.data()+p),len);p+=len;
    }
    if (payload_size - p != 64 || state.sequence == 0)
        return core::Result<ProfileTrustStoreState>::Failure(
            IntegrityError("Missing authenticated snapshot signature or invalid sequence"));
    state.root_signature.assign(b.begin() + p, b.begin() + p + 64);
    p += 64;
    if (p != payload_size)
        return core::Result<ProfileTrustStoreState>::Failure(IntegrityError("Trailing snapshot data"));
    return core::Result<ProfileTrustStoreState>::Success(std::move(state));
}
std::vector<std::uint8_t> Encode(const ProfileTrustStoreState& s,const ISha256Provider& sha,bool* ok) {
    std::vector<std::uint8_t> b={'A','Z','T','S'};
    Put64(&b,s.sequence);Put32(&b,static_cast<std::uint32_t>(s.keys.size()));
    for(const auto& k:s.keys) {
        if(k.key_id.empty()||k.key_id.size()>64||k.ed25519_public_key.size()!=32){*ok=false;return {};}
        b.push_back(static_cast<std::uint8_t>(k.key_id.size()));
        b.insert(b.end(),k.key_id.begin(),k.key_id.end());
        b.insert(b.end(),k.ed25519_public_key.begin(),k.ed25519_public_key.end());
        b.push_back(k.revoked?1:0);
    }
    if (s.root_signature.size() != 64) { *ok = false; return {}; }
    Put32(&b,static_cast<std::uint32_t>(s.permanently_revoked_key_ids.size()));
    for(const auto& id:s.permanently_revoked_key_ids) {
        if(id.empty()||id.size()>64){*ok=false;return {};}
        b.push_back(static_cast<std::uint8_t>(id.size()));b.insert(b.end(),id.begin(),id.end());
    }
    b.insert(b.end(),s.root_signature.begin(),s.root_signature.end());
    std::array<std::uint8_t,32> digest{};
    if(!sha.Digest(b.data(),b.size(),&digest)){*ok=false;return {};}
    b.insert(b.end(),digest.begin(),digest.end());*ok=b.size()<=kMaxFile;return *ok?b:std::vector<std::uint8_t>{};
}
} // namespace

PosixProfileTrustStorePersistence::PosixProfileTrustStorePersistence(
    int directory_fd,const ISha256Provider& sha,std::string state_file)
    :directory_fd_(directory_fd),sha256_(sha),state_file_(std::move(state_file)){}

core::Result<ProfileTrustStoreState> PosixProfileTrustStorePersistence::Load() {
    struct stat dir_stat{};
    if(directory_fd_<0||state_file_.empty()||state_file_=="."||state_file_==".."||
       state_file_==".profile-trust-v1.lock"||state_file_.find('/')!=std::string::npos||
       fstat(directory_fd_,&dir_stat)!=0||!S_ISDIR(dir_stat.st_mode))
        return core::Result<ProfileTrustStoreState>::Failure(IoError("Invalid trusted directory descriptor or filename"));
    int lockfd=openat(directory_fd_,".profile-trust-v1.lock",O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
    if(lockfd<0) return core::Result<ProfileTrustStoreState>::Failure(IoError("Cannot open trust-store lock"));
    Lock lock(lockfd);
    if(!lock.ok()){close(lockfd);return core::Result<ProfileTrustStoreState>::Failure(IoError("Cannot lock trust store"));}
    auto result=ReadState(directory_fd_,state_file_,sha256_);close(lockfd);return result;
}

core::Result<bool> PosixProfileTrustStorePersistence::Commit(
    std::uint64_t expected,const ProfileTrustStoreState& next) {
    struct stat dir_stat{};
    if(directory_fd_<0||state_file_.empty()||state_file_=="."||state_file_==".."||
       state_file_==".profile-trust-v1.lock"||state_file_.find('/')!=std::string::npos||
       fstat(directory_fd_,&dir_stat)!=0||!S_ISDIR(dir_stat.st_mode)||
       next.sequence<=expected||next.keys.empty()||next.keys.size()>kMaxKeys||
       next.permanently_revoked_key_ids.size()>kMaxRevoked)
        return core::Result<bool>::Failure(IoError("Invalid trust-store commit request"));
    int lockfd=openat(directory_fd_,".profile-trust-v1.lock",O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
    if(lockfd<0) return core::Result<bool>::Failure(IoError("Cannot open trust-store lock"));
    Lock lock(lockfd);
    if(!lock.ok()){close(lockfd);return core::Result<bool>::Failure(IoError("Cannot lock trust store"));}
    auto current=ReadState(directory_fd_,state_file_,sha256_);
    if(!current.ok()||current.value().sequence!=expected){close(lockfd);return core::Result<bool>::Success(false);}
    bool encoded_ok=false;auto bytes=Encode(next,sha256_,&encoded_ok);
    if(!encoded_ok){close(lockfd);return core::Result<bool>::Failure(IntegrityError("Next trust-store state invalid"));}
    const std::string temp="."+state_file_+".tmp."+std::to_string(getpid());
    int fd=openat(directory_fd_,temp.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0){close(lockfd);return core::Result<bool>::Failure(IoError("Cannot create trust-store temporary file"));}
    bool ok=WriteAll(fd,bytes)&&fsync(fd)==0;
    if(close(fd)!=0)ok=false;
    if(ok) ok=renameat(directory_fd_,temp.c_str(),directory_fd_,state_file_.c_str())==0;
    if(ok) ok=fsync(directory_fd_)==0;
    if(!ok){
        // adamz-audit-allow: SA-SYS-001 reason=best-effort staging cleanup on already-failed commit
        (void)unlinkat(directory_fd_,temp.c_str(),0);
        close(lockfd);
        return core::Result<bool>::Failure(IoError("Atomic trust-store commit failed"));
    }
    close(lockfd);return core::Result<bool>::Success(true);
}
} // namespace adamz::device
