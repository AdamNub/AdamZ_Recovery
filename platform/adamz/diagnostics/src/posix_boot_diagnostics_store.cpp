#include "adamz/diagnostics/posix_boot_diagnostics_store.h"
#include "adamz/diagnostics/posix_diagnostics_retention_manager.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace adamz::diagnostics {
namespace {
constexpr char kActive[] = "boot-diagnostics.bin";
constexpr char kLock[] = "boot-diagnostics.lock";
constexpr char kMagic[] = {'A','Z','B','D'};
constexpr std::uint32_t kMaxPayload = 1024;

struct Fd {
    explicit Fd(int fd = -1) : value(fd) {}
    ~Fd() { Close(); }
    void Close() { if (value >= 0) { close(value); value = -1; } }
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
bool Get32(const std::uint8_t* p, std::uint32_t& v) {
    v=0; for(unsigned i=0;i<4;++i) v|=static_cast<std::uint32_t>(p[i])<<(i*8);
    return true;
}
bool Get64(const std::uint8_t* p, std::uint64_t& v) {
    v=0; for(unsigned i=0;i<8;++i) v|=static_cast<std::uint64_t>(p[i])<<(i*8);
    return true;
}
bool GetString(const std::uint8_t* data, std::size_t size, std::size_t* offset,
               std::size_t maximum, std::string* value) {
    if (*offset > size || size - *offset < 4) return false;
    std::uint32_t length=0; Get32(data + *offset, length); *offset += 4;
    if (length == 0 || length > maximum || length > size - *offset) return false;
    value->assign(reinterpret_cast<const char*>(data + *offset), length);
    *offset += length;
    return true;
}
bool DecodePayload(const std::uint8_t* data, std::size_t size,
                   BootDiagnosticEvent* event) {
    if (size < 20 || event == nullptr) return false;
    std::size_t offset=0;
    if (!Get64(data + offset, event->sequence)) return false;
    offset += 8;
    if (!Get64(data + offset, event->timestamp_unix_seconds)) return false;
    offset += 8;
    if (!GetString(data, size, &offset, 96, &event->boot_session_id)) return false;
    if (size - offset < 2) return false;
    const auto severity=data[offset++];
    const auto source=data[offset++];
    if (severity > 3 || source > 10) return false;
    event->severity=static_cast<DiagnosticSeverity>(severity);
    event->source=static_cast<DiagnosticSource>(source);
    if (!GetString(data, size, &offset, 96, &event->code) ||
        !GetString(data, size, &offset, 512, &event->summary) ||
        offset != size || event->sequence == 0 || event->timestamp_unix_seconds == 0)
        return false;
    return true;
}
std::uint32_t Crc32(const std::uint8_t* p, std::size_t n) {
    std::uint32_t crc=0xffffffffU;
    for(std::size_t i=0;i<n;++i) { crc^=p[i]; for(unsigned j=0;j<8;++j)
        crc=(crc>>1)^((crc&1U)?0xedb88320U:0U); }
    return ~crc;
}
void PutString(std::vector<std::uint8_t>& out,const std::string& s) {
    Put32(out,static_cast<std::uint32_t>(s.size()));
    out.insert(out.end(),s.begin(),s.end());
}
bool Encode(const BootDiagnosticEvent& e,std::vector<std::uint8_t>& frame) {
    if(e.sequence==0||e.timestamp_unix_seconds==0||e.boot_session_id.empty()||
       e.boot_session_id.size()>96||e.code.empty()||e.code.size()>96||
       e.summary.empty()||e.summary.size()>512||
       static_cast<unsigned>(e.severity)>3||static_cast<unsigned>(e.source)>10)
        return false;
    std::vector<std::uint8_t> payload;
    Put64(payload,e.sequence); Put64(payload,e.timestamp_unix_seconds);
    PutString(payload,e.boot_session_id);
    payload.push_back(static_cast<std::uint8_t>(e.severity));
    payload.push_back(static_cast<std::uint8_t>(e.source));
    PutString(payload,e.code); PutString(payload,e.summary);
    if(payload.size()>kMaxPayload) return false;
    frame.insert(frame.end(),kMagic,kMagic+4);
    Put32(frame,static_cast<std::uint32_t>(payload.size()));
    frame.insert(frame.end(),payload.begin(),payload.end());
    Put32(frame,Crc32(frame.data(),frame.size()));
    return true;
}
bool ReadAllAt(int fd,std::uint8_t* p,std::size_t n,off_t off) {
    std::size_t done=0;
    while(done<n) { ssize_t got=pread(fd,p+done,n-done,off+static_cast<off_t>(done));
        if(got<0&&errno==EINTR) continue;
        if(got<=0) return false;
        done+=static_cast<std::size_t>(got);
    }
    return true;
}
bool WriteAll(int fd,const std::uint8_t* p,std::size_t n) {
    std::size_t done=0;
    while(done<n) { ssize_t put=write(fd,p+done,n-done);
        if(put<0&&errno==EINTR) continue;
        if(put<=0) { if(put==0) errno=EIO; return false; }
        done+=static_cast<std::size_t>(put);
    }
    return true;
}
bool ValidateAndRepairFile(int fd,std::uint64_t size,std::uint64_t max_file_bytes) {
    if(size>max_file_bytes) return false;
    std::uint64_t off=0;
    while(off<size) {
        // A short final header is a torn append. Preserve all complete frames
        // and discard only the incomplete tail.
        if(size-off<12) {
            return ftruncate(fd,static_cast<off_t>(off))==0&&fdatasync(fd)==0;
        }
        std::uint8_t head[8];
        if(!ReadAllAt(fd,head,sizeof(head),static_cast<off_t>(off))||
           std::memcmp(head,kMagic,4)!=0) return false;
        std::uint32_t len=0; Get32(head+4,len);
        if(len==0||len>kMaxPayload) return false;
        const std::uint64_t frame_size=12ULL+len;
        if(size-off<frame_size) {
            return ftruncate(fd,static_cast<off_t>(off))==0&&fdatasync(fd)==0;
        }
        std::vector<std::uint8_t> frame(static_cast<std::size_t>(frame_size));
        if(!ReadAllAt(fd,frame.data(),frame.size(),static_cast<off_t>(off)))
            return false;
        std::uint32_t stored=0; Get32(frame.data()+frame.size()-4,stored);
        if(stored!=Crc32(frame.data(),frame.size()-4)) {
            // A complete frame with a bad checksum is committed-history
            // corruption, even when it is the final frame. Never truncate it.
            return false;
        }
        off+=frame_size;
    }
    return true;
}
constexpr char kCompactionTemp[] = ".boot-diagnostics.compact.tmp";

bool RemoveStaleCompactionTemp(int dirfd) {
    struct stat st{};
    if (fstatat(dirfd, kCompactionTemp, &st, AT_SYMLINK_NOFOLLOW) != 0)
        return errno == ENOENT;
    if (!S_ISREG(st.st_mode) || st.st_uid != geteuid() || st.st_nlink != 1 ||
        (st.st_mode & 0077) != 0) { errno = EPERM; return false; }
    return unlinkat(dirfd, kCompactionTemp, 0) == 0 && fsync(dirfd) == 0;
}

// Caller holds the inter-process lock in the verified private directory.
// Evict the minimum number of oldest complete frames, then atomically publish
// retained history plus the new frame. Before rename, the old log is untouched.
bool CompactAndAppend(int dirfd, int oldfd, std::uint64_t old_size,
                      const std::vector<std::uint8_t>& new_frame,
                      std::uint64_t max_file_bytes) {
    if (new_frame.size() > max_file_bytes ||
        !RemoveStaleCompactionTemp(dirfd)) return false;
    std::uint64_t drop = 0;
    while (old_size - drop + new_frame.size() > max_file_bytes) {
        if (old_size - drop < 12) { errno = EIO; return false; }
        std::uint8_t head[8];
        if (!ReadAllAt(oldfd, head, sizeof(head), static_cast<off_t>(drop)) ||
            std::memcmp(head, kMagic, 4) != 0) { errno = EIO; return false; }
        std::uint32_t length = 0; Get32(head + 4, length);
        const std::uint64_t frame_size = 12ULL + length;
        if (length == 0 || length > kMaxPayload || frame_size > old_size - drop) {
            errno = EIO; return false;
        }
        drop += frame_size;
    }

    Fd output(openat(dirfd, kCompactionTemp,
                     O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (output.value < 0) return false;
    bool ok = fchmod(output.value, 0600) == 0;
    std::uint8_t buffer[16384];
    std::uint64_t offset = drop;
    while (ok && offset < old_size) {
        const std::size_t count = static_cast<std::size_t>(
            std::min<std::uint64_t>(sizeof(buffer), old_size - offset));
        ok = ReadAllAt(oldfd, buffer, count, static_cast<off_t>(offset)) &&
             WriteAll(output.value, buffer, count);
        offset += count;
    }
    if (ok) ok = WriteAll(output.value, new_frame.data(), new_frame.size());
    if (ok) ok = fdatasync(output.value) == 0;
    struct stat old_st{}, named_st{}, new_st{};
    if (ok) ok = fstat(oldfd, &old_st) == 0 &&
                 fstatat(dirfd, kActive, &named_st, AT_SYMLINK_NOFOLLOW) == 0 &&
                 old_st.st_dev == named_st.st_dev && old_st.st_ino == named_st.st_ino &&
                 fstat(output.value, &new_st) == 0 && S_ISREG(new_st.st_mode) &&
                 new_st.st_uid == geteuid() && new_st.st_nlink == 1 &&
                 (new_st.st_mode & 0077) == 0;
    if (ok) ok = renameat(dirfd, kCompactionTemp, dirfd, kActive) == 0;
    if (ok) ok = fsync(dirfd) == 0;
    if (!ok) {
        // adamz-audit-allow: SA-SYS-001 reason=best-effort compaction temp cleanup after failed commit
        (void)unlinkat(dirfd, kCompactionTemp, 0);
        // adamz-audit-allow: SA-SYS-001 reason=best-effort dir sync after already-failed compaction commit
        (void)fsync(dirfd);
    }
    return ok;
}

int OpenLock(int dirfd) {
    int fd=openat(dirfd,kLock,O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0) return -1;
    struct stat st{};
    if(fstat(fd,&st)!=0||!S_ISREG(st.st_mode)||st.st_uid!=geteuid()||st.st_nlink!=1||(st.st_mode&0077)!=0) {
        close(fd); errno=EPERM; return -1;
    }
    return fd;
}
int OpenLog(int dirfd) {
    int fd=openat(dirfd,kActive,O_RDWR|O_APPEND|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0) return -1;
    struct stat st{};
    if(fstat(fd,&st)!=0||!S_ISREG(st.st_mode)||st.st_uid!=geteuid()||st.st_nlink!=1||(st.st_mode&0077)!=0||st.st_size<0) {
        close(fd); errno=EPERM; return -1;
    }
    return fd;
}
} // namespace

PosixBootDiagnosticsStore::PosixBootDiagnosticsStore(
        std::string path, std::uint64_t max_file_bytes)
    : directory_path_(std::move(path)),
      max_file_bytes_(max_file_bytes == 0 || max_file_bytes > kDefaultMaxFileBytes
                          ? kDefaultMaxFileBytes : max_file_bytes) {}

bool PosixBootDiagnosticsStore::Initialize() try {
    std::lock_guard<std::mutex> lock(mutex_);
    initialized_=false;
    if(directory_path_.empty()) return false;
    Fd dir(open(directory_path_.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
    if(dir.value<0) return false;
    struct stat ds{};
    if(fstat(dir.value,&ds)!=0||!S_ISDIR(ds.st_mode)||ds.st_uid!=geteuid()||(ds.st_mode&0077)!=0) return false;
    Fd lockfd(OpenLock(dir.value));
    if(lockfd.value<0||flock(lockfd.value,LOCK_EX)!=0) return false;
    if (!RemoveStaleCompactionTemp(dir.value)) {
        (void)flock(lockfd.value, LOCK_UN); return false;
    }
    Fd file(OpenLog(dir.value));
    if(file.value<0) { (void)flock(lockfd.value,LOCK_UN); return false; }
    struct stat fs{};
    constexpr std::uint64_t kLegacyMaxFileBytes = 4ULL * 1024ULL * 1024ULL;
    bool ok=fstat(file.value,&fs)==0&&fs.st_size>=0&&
            ValidateAndRepairFile(file.value,static_cast<std::uint64_t>(fs.st_size),
                                  kLegacyMaxFileBytes);
    // Migrate the former 4 MiB event-only journal into the new 2 MiB
    // partition without losing frame integrity. Only oldest complete frames
    // are removed; the new compacted file is atomically published.
    if(ok && static_cast<std::uint64_t>(fs.st_size)>max_file_bytes_) {
        const std::vector<std::uint8_t> no_new_record;
        ok=CompactAndAppend(dir.value,file.value,
                            static_cast<std::uint64_t>(fs.st_size),
                            no_new_record,max_file_bytes_);
        if(ok) {
            file.Close();
            file.value=OpenLog(dir.value);
            ok=file.value>=0 && fstat(file.value,&fs)==0 && fs.st_size>=0 &&
               ValidateAndRepairFile(file.value,static_cast<std::uint64_t>(fs.st_size),
                                     max_file_bytes_);
        }
    }
    file.Close();
    if(ok) ok=PosixDiagnosticsRetentionManager::EnforceLocked(
        dir.value, std::min(max_file_bytes_,
                            PosixDiagnosticsRetentionManager::kMaxArchiveBytes));
    if(ok) ok=fsync(dir.value)==0;
    (void)flock(lockfd.value,LOCK_UN);
    initialized_=ok;
    return ok;
} catch (...) {
    initialized_=false;
    return false;
}

bool PosixBootDiagnosticsStore::Append(const BootDiagnosticEvent& event) try {
    std::lock_guard<std::mutex> lock(mutex_);
    if(!initialized_) return false;
    std::vector<std::uint8_t> frame;
    if(!Encode(event,frame)) return false;
    Fd dir(open(directory_path_.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
    if(dir.value<0) return false;
    Fd lockfd(OpenLock(dir.value));
    if(lockfd.value<0||flock(lockfd.value,LOCK_EX)!=0) return false;
    if (!RemoveStaleCompactionTemp(dir.value) ||
        !PosixDiagnosticsRetentionManager::MakeRoomLocked(
            dir.value, frame.size(),
            std::min(max_file_bytes_,
                     PosixDiagnosticsRetentionManager::kMaxArchiveBytes))) {
        (void)flock(lockfd.value, LOCK_UN); return false;
    }
    Fd file(OpenLog(dir.value));
    if(file.value<0) { (void)flock(lockfd.value,LOCK_UN); return false; }
    struct stat st{};
    bool ok=fstat(file.value,&st)==0&&st.st_size>=0&&
            ValidateAndRepairFile(file.value,static_cast<std::uint64_t>(st.st_size),max_file_bytes_);
    // Re-read size after validation. At capacity, evict only whole oldest
    // frames and atomically publish retained history plus the new record.
    if(ok) ok=fstat(file.value,&st)==0&&st.st_size>=0;
    if(ok && static_cast<std::uint64_t>(st.st_size)+frame.size()>max_file_bytes_) {
        ok=CompactAndAppend(dir.value, file.value,
                            static_cast<std::uint64_t>(st.st_size),
                            frame, max_file_bytes_);
    } else if(ok) {
        ok=WriteAll(file.value,frame.data(),frame.size())&&fdatasync(file.value)==0;
        if(ok) ok=fsync(dir.value)==0;
    }
    (void)flock(lockfd.value,LOCK_UN);
    if(!ok) initialized_=false;
    return ok;
} catch (...) {
    initialized_=false;
    return false;
}

// Caller holds mutex_ and the inter-process lock.
bool PosixBootDiagnosticsStore::ReadValidatedLocked(
        std::vector<BootDiagnosticEvent>* events) {
    events->clear();
    Fd dir(open(directory_path_.c_str(), O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW));
    if (dir.value < 0) return false;
    Fd lockfd(OpenLock(dir.value));
    if (lockfd.value < 0 || flock(lockfd.value, LOCK_EX) != 0) return false;

    const char* names[] = {kActive};
    bool ok = true;
    for (const char* name : names) {
        Fd file(openat(dir.value, name, O_RDWR|O_CLOEXEC|O_NOFOLLOW));
        if (file.value < 0) {
            if (errno == ENOENT) continue;
            ok = false; break;
        }
        struct stat st{};
        if (fstat(file.value, &st) != 0 || !S_ISREG(st.st_mode) ||
            st.st_uid != geteuid() || st.st_nlink != 1 ||
            (st.st_mode & 0077) != 0 || st.st_size < 0 ||
            !ValidateAndRepairFile(file.value, static_cast<std::uint64_t>(st.st_size), max_file_bytes_) ||
            fstat(file.value, &st) != 0 || st.st_size < 0) {
            ok = false; break;
        }
        std::uint64_t offset = 0;
        const auto file_size = static_cast<std::uint64_t>(st.st_size);
        while (offset < file_size) {
            if (events->size() >= kMaxReadableEvents) { ok = false; errno = E2BIG; break; }
            std::uint8_t head[8];
            if (!ReadAllAt(file.value, head, sizeof(head), static_cast<off_t>(offset)) ||
                std::memcmp(head, kMagic, 4) != 0) { ok = false; break; }
            std::uint32_t length=0; Get32(head + 4, length);
            if (length == 0 || length > kMaxPayload) { ok = false; break; }
            const std::size_t frame_size = 12U + length;
            std::vector<std::uint8_t> frame(frame_size);
            if (!ReadAllAt(file.value, frame.data(), frame.size(),
                           static_cast<off_t>(offset))) { ok = false; break; }
            std::uint32_t stored=0;
            Get32(frame.data() + frame.size() - 4, stored);
            if (stored != Crc32(frame.data(), frame.size() - 4)) { ok = false; break; }
            BootDiagnosticEvent event;
            if (!DecodePayload(frame.data() + 8, length, &event)) { ok = false; break; }
            events->push_back(std::move(event));
            offset += frame_size;
        }
        if (!ok) break;
    }
    (void)flock(lockfd.value, LOCK_UN);
    return ok;
}

bool PosixBootDiagnosticsStore::ReadAll(
        std::vector<BootDiagnosticEvent>* events) try {
    if (events == nullptr) return false;
    events->clear();
    if (!Initialize()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ReadValidatedLocked(events)) { events->clear(); return false; }
    return true;
} catch (...) {
    if (events != nullptr) events->clear();
    return false;
}

bool PosixBootDiagnosticsStore::ReadRecent(
        std::size_t max_events, std::vector<BootDiagnosticEvent>* events) try {
    if (events == nullptr) return false;
    events->clear();
    if (max_events == 0) return true;
    if (max_events > kMaxReadableEvents) max_events = kMaxReadableEvents;
    if (!Initialize()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!ReadValidatedLocked(events)) { events->clear(); return false; }
    if (events->size() > max_events)
        events->erase(events->begin(), events->end() - static_cast<std::ptrdiff_t>(max_events));
    return true;
} catch (...) {
    if (events != nullptr) events->clear();
    return false;
}

}  // namespace adamz::diagnostics
