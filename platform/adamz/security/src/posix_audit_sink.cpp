#include "adamz/security/posix_audit_sink.h"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace adamz::security {
namespace {
constexpr char kFileName[] = "audit.bin";
constexpr char kMagic[] = {'A','Z','A','U'};
constexpr std::size_t kMaxRecord = 1024;
constexpr std::uint64_t kMaxLogBytes = 64ULL * 1024ULL * 1024ULL;
constexpr std::uint32_t kMaxRecords = 100000;

struct Fd {
    explicit Fd(int value = -1) : value(value) {}
    ~Fd() { if (value >= 0) close(value); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int value;
};

void Put32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (unsigned i=0;i<4;++i) out.push_back(static_cast<std::uint8_t>(v>>(i*8)));
}
void Put64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (unsigned i=0;i<8;++i) out.push_back(static_cast<std::uint8_t>(v>>(i*8)));
}
bool Get32(const std::vector<std::uint8_t>& b,std::size_t& p,std::uint32_t& v) {
    if(p>b.size()||b.size()-p<4)return false; v=0;
    for(unsigned i=0;i<4;++i)v|=static_cast<std::uint32_t>(b[p++])<<(i*8);
    return true;
}
bool Get64(const std::vector<std::uint8_t>& b,std::size_t& p,std::uint64_t& v) {
    if(p>b.size()||b.size()-p<8)return false; v=0;
    for(unsigned i=0;i<8;++i)v|=static_cast<std::uint64_t>(b[p++])<<(i*8);
    return true;
}
std::uint32_t Crc32(const std::uint8_t* data,std::size_t size) {
    std::uint32_t crc=0xffffffffU;
    for(std::size_t i=0;i<size;++i){crc^=data[i];for(unsigned j=0;j<8;++j)
        crc=(crc>>1)^((crc&1U)?0xedb88320U:0U);}
    return ~crc;
}
void PutString(std::vector<std::uint8_t>& out,const std::string& s) {
    Put32(out,static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(),s.begin(),s.end());
}
bool GetString(const std::vector<std::uint8_t>& b,std::size_t& p,
               std::size_t max,std::string& s) {
    std::uint32_t n=0;if(!Get32(b,p,n)||n==0||n>max||p>b.size()||b.size()-p<n)return false;
    s.assign(reinterpret_cast<const char*>(b.data()+p),n);p+=n;
    for(unsigned char c:s)if(c<0x20||c==0x7f)return false;
    return true;
}
bool Encode(const AuditEvent& e,std::vector<std::uint8_t>& frame) {
    if(e.sequence==0||e.actor_id.empty()||e.actor_id.size()>96||
       e.action.empty()||e.action.size()>96||e.target_reference.empty()||
       e.target_reference.size()>256||e.decision.empty()||e.decision.size()>32||
       e.reason_code.empty()||e.reason_code.size()>96)return false;
    std::vector<std::uint8_t> payload;
    Put64(payload,e.sequence);Put64(payload,e.timestamp_seconds);
    PutString(payload,e.actor_id);PutString(payload,e.action);
    PutString(payload,e.target_reference);PutString(payload,e.decision);
    PutString(payload,e.reason_code);
    if(payload.size()>kMaxRecord)return false;
    frame.insert(frame.end(),kMagic,kMagic+4);
    Put32(frame,static_cast<std::uint32_t>(payload.size()));
    frame.insert(frame.end(),payload.begin(),payload.end());
    Put32(frame,Crc32(frame.data(),frame.size()));
    return true;
}
bool ReadAt(int fd,std::uint8_t* out,std::size_t size,std::uint64_t offset) {
    std::size_t done=0;
    while(done<size){ssize_t n=pread(fd,out+done,size-done,static_cast<off_t>(offset+done));
        if(n<0){if(errno==EINTR)continue;return false;}if(n==0)return false;done+=static_cast<std::size_t>(n);}
    return true;
}
bool WriteAll(int fd,const std::uint8_t* data,std::size_t size) {
    std::size_t done=0;
    while(done<size){ssize_t n=write(fd,data+done,size-done);
        if(n<0){if(errno==EINTR)continue;return false;}if(n==0){errno=EIO;return false;}
        done+=static_cast<std::size_t>(n);}
    return true;
}
// Returns the next expected sequence. Any torn frame, checksum error, gap,
// oversized file, or malformed field fails closed without modifying the log.
bool Scan(int fd,std::uint64_t size,std::uint64_t& next) {
    if(size>kMaxLogBytes)return false;
    std::uint64_t offset=0;next=1;std::uint32_t count=0;
    while(offset<size){
        std::uint8_t head[8];
        if(size-offset<8||!ReadAt(fd,head,sizeof(head),offset))return false;
        if(std::memcmp(head,kMagic,4)!=0)return false;
        std::uint32_t length=static_cast<std::uint32_t>(head[4])|
            (static_cast<std::uint32_t>(head[5])<<8)|
            (static_cast<std::uint32_t>(head[6])<<16)|
            (static_cast<std::uint32_t>(head[7])<<24);
        if(length==0||length>kMaxRecord||size-offset<8ULL+length+4ULL)return false;
        std::vector<std::uint8_t> frame(8+length+4);
        if(!ReadAt(fd,frame.data(),frame.size(),offset))return false;
        std::size_t cp=frame.size()-4;std::uint32_t stored=0;
        if(!Get32(frame,cp,stored)||stored!=Crc32(frame.data(),frame.size()-4))return false;
        std::vector<std::uint8_t> payload(frame.begin()+8,frame.end()-4);
        std::size_t p=0;std::uint64_t sequence=0,timestamp=0;std::string field;
        if(!Get64(payload,p,sequence)||!Get64(payload,p,timestamp)||sequence!=next||
           !GetString(payload,p,96,field)||!GetString(payload,p,96,field)||
           !GetString(payload,p,256,field)||!GetString(payload,p,32,field)||
           !GetString(payload,p,96,field)||p!=payload.size())return false;
        if(next==std::numeric_limits<std::uint64_t>::max())return false;
        ++next;++count;if(count>kMaxRecords)return false;offset+=frame.size();
    }
    return true;
}

bool SafeDirectory(const struct stat& status) {
    return S_ISDIR(status.st_mode) && (status.st_mode & 0022) == 0;
}
bool SafeAuditFile(const struct stat& file, const struct stat& directory) {
    return S_ISREG(file.st_mode) && file.st_uid == directory.st_uid &&
           file.st_nlink == 1 && (file.st_mode & 0077) == 0 &&
           file.st_size >= 0;
}
} // namespace

bool PosixAuditSink::Initialize() {
    std::lock_guard<std::mutex> guard(mutex_);
    initialized_=false;
    next_sequence_=1;
    Fd directory(directories_.OpenAuditDirectory());
    if(directory.value<0)return false;
    struct stat ds{};if(fstat(directory.value,&ds)!=0||!SafeDirectory(ds))return false;
    int raw=openat(directory.value,kFileName,
                   O_RDWR|O_APPEND|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    const bool created=raw>=0;
    if(raw<0&&errno==EEXIST) {
        raw=openat(directory.value,kFileName,
                   O_RDWR|O_APPEND|O_CLOEXEC|O_NOFOLLOW);
    }
    if(raw<0)return false;
    Fd file(raw);
    // Persist the directory entry when this process creates the log. A
    // successful file fdatasync alone does not guarantee the name survives
    // a sudden power loss.
    if(created&&fsync(directory.value)!=0)return false;
    if(flock(file.value,LOCK_EX)!=0)return false;
    struct stat fs{};
    if(fstat(file.value,&fs)!=0||!SafeAuditFile(fs,ds)) {
        (void)flock(file.value,LOCK_UN);
        return false;
    }
    std::uint64_t next=1;
    const bool valid=Scan(file.value,static_cast<std::uint64_t>(fs.st_size),next);
    (void)flock(file.value,LOCK_UN);
    if(!valid)return false;
    next_sequence_=next;initialized_=true;return true;
}

bool PosixAuditSink::GetNextSequence(std::uint64_t& next) {
    std::lock_guard<std::mutex> guard(mutex_);
    if (!initialized_) return false;
    Fd directory(directories_.OpenAuditDirectory());
    if (directory.value < 0) { initialized_ = false; return false; }
    struct stat ds{};
    if (fstat(directory.value, &ds) != 0 || !SafeDirectory(ds)) {
        initialized_ = false;
        return false;
    }
    int raw = openat(directory.value, kFileName, O_RDWR | O_APPEND |
                     O_CLOEXEC | O_NOFOLLOW);
    if (raw < 0) { initialized_ = false; return false; }
    Fd file(raw);
    if (flock(file.value, LOCK_EX) != 0) { initialized_ = false; return false; }
    struct stat fs{};
    std::uint64_t disk_next = 1;
    const bool valid = fstat(file.value, &fs) == 0 &&
        SafeAuditFile(fs, ds) &&
        Scan(file.value, static_cast<std::uint64_t>(fs.st_size), disk_next);
    (void)flock(file.value, LOCK_UN);
    if (!valid) { initialized_ = false; return false; }
    next_sequence_ = disk_next;
    next = disk_next;
    return true;
}

bool PosixAuditSink::Append(const AuditEvent& event) {
    std::lock_guard<std::mutex> guard(mutex_);
    if(!initialized_||event.sequence!=next_sequence_||
       event.sequence==std::numeric_limits<std::uint64_t>::max())return false;
    std::vector<std::uint8_t> frame;if(!Encode(event,frame))return false;
    Fd directory(directories_.OpenAuditDirectory());if(directory.value<0)return false;
    struct stat ds{};if(fstat(directory.value,&ds)!=0||!SafeDirectory(ds))return false;
    int raw=openat(directory.value,kFileName,O_RDWR|O_APPEND|O_CLOEXEC|O_NOFOLLOW);
    if(raw<0)return false;Fd file(raw);
    struct stat fs{};
    if(fstat(file.value,&fs)!=0||!SafeAuditFile(fs,ds)||
       flock(file.value,LOCK_EX)!=0)return false;
    // Re-stat after the inter-process lock: another process may have appended
    // between open/fstat and lock acquisition.
    bool valid_file = fstat(file.value,&fs)==0&&SafeAuditFile(fs,ds)&&
        static_cast<std::uint64_t>(fs.st_size)<=kMaxLogBytes-frame.size();
    std::uint64_t disk_next=1;
    if(valid_file) {
        valid_file = Scan(file.value,static_cast<std::uint64_t>(fs.st_size),disk_next);
    }
    if(!valid_file) {
        (void)flock(file.value,LOCK_UN);
        initialized_=false;
        return false;
    }
    // A different process may have appended after GetNextSequence(). This is
    // a recoverable stale-writer conflict, not file corruption; retain the
    // initialized sink so the next logger call can rescan and continue.
    if(disk_next!=event.sequence) {
        next_sequence_=disk_next;
        (void)flock(file.value,LOCK_UN);
        return false;
    }
    const bool written=WriteAll(file.value,frame.data(),frame.size())&&
                       fdatasync(file.value)==0;
    (void)flock(file.value,LOCK_UN);
    if(!written){initialized_=false;return false;}
    next_sequence_=disk_next+1;
    return true;
}
} // namespace adamz::security
