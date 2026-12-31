#include "adamz/backup/posix_file_backup_archive.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>
#include <set>
#include <utility>

namespace adamz::backup {
namespace {
constexpr std::uint32_t kChunkLimit = 1024U * 1024U;
constexpr std::size_t kManifestLimit = 32U * 1024U * 1024U;
constexpr std::size_t kEntryLimit = 100000;
core::Error ArchiveError(core::ErrorCode code, const std::string& message) {
    return {code, message, "posix-file-backup-archive", code == core::ErrorCode::kIoFailure, false};
}
bool SafeComponent(const std::string& value) {
    if (value.empty() || value == "." || value == ".." || value.size() > 255 ||
        value == "manifest.bin" || value == "manifest.tmp") return false;
    for (const unsigned char c : value)
        if (c == '/' || c == '\\' || c == 0 || c < 0x20 || c == 0x7f) return false;
    return true;
}
bool SafeToken(const std::string& value) {
    if (value.empty() || value.size() > 64) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}
bool WriteAll(int fd, const std::uint8_t* data, std::size_t size) {
    std::size_t done = 0;
    while (done < size) {
        const auto n = write(fd, data + done, size - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        done += static_cast<std::size_t>(n);
    }
    return true;
}
void U32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i=0;i<4;++i) out.push_back(static_cast<std::uint8_t>(v >> (8*i)));
}
void U64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i=0;i<8;++i) out.push_back(static_cast<std::uint8_t>(v >> (8*i)));
}
void Str(std::vector<std::uint8_t>& out, const std::string& v) {
    U32(out, static_cast<std::uint32_t>(v.size()));
    out.insert(out.end(), v.begin(), v.end());
}
core::Result<std::vector<std::uint8_t>> Encode(const FileBackupManifest& m) {
    if (m.format_version != 1 || m.entries.empty() || m.entries.size() > kEntryLimit)
        return core::Result<std::vector<std::uint8_t>>::Failure(
            ArchiveError(core::ErrorCode::kInvalidArgument, "File backup manifest bounds are invalid."));
    std::vector<std::uint8_t> out{'A','D','A','M','Z','F','B','1'};
    U32(out,m.format_version); U64(out,m.total_bytes);
    U32(out,static_cast<std::uint32_t>(m.entries.size()));
    std::set<std::string> paths;
    std::uint64_t total = 0;
    for (const auto& e : m.entries) {
        if (!PosixFileBackupArchive::ValidRelativePath(e.relative_path) ||
            !paths.insert(e.relative_path).second ||
            (e.type == FileBackupEntryType::kRegularFile &&
             (e.content_digest.size()!=64 || e.size_bytes > m.total_bytes ||
              !std::all_of(e.content_digest.begin(), e.content_digest.end(), [](unsigned char c) {
                  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
              }))) ||
            (e.type == FileBackupEntryType::kDirectory && (e.size_bytes!=0 || !e.content_digest.empty())))
            return core::Result<std::vector<std::uint8_t>>::Failure(
                ArchiveError(core::ErrorCode::kInvalidArgument, "File backup manifest entry is invalid."));
        if (e.type == FileBackupEntryType::kRegularFile) {
            if (e.size_bytes > std::numeric_limits<std::uint64_t>::max() - total) return core::Result<std::vector<std::uint8_t>>::Failure(
                ArchiveError(core::ErrorCode::kInvalidArgument, "File backup total size overflows."));
            total += e.size_bytes;
        }
        Str(out,e.relative_path); out.push_back(e.type==FileBackupEntryType::kDirectory?1:0);
        U64(out,e.size_bytes); U32(out,e.mode); U64(out,static_cast<std::uint64_t>(e.modified_time_ns));
        U64(out,static_cast<std::uint64_t>(e.change_time_ns)); Str(out,e.content_digest);
        if (out.size()>kManifestLimit) return core::Result<std::vector<std::uint8_t>>::Failure(
            ArchiveError(core::ErrorCode::kResourceBusy,"File backup manifest exceeds size limit."));
    }
    if (total != m.total_bytes) return core::Result<std::vector<std::uint8_t>>::Failure(
        ArchiveError(core::ErrorCode::kIntegrityFailure, "File backup total size does not match its entries."));
    return core::Result<std::vector<std::uint8_t>>::Success(std::move(out));
}
struct Fd { int value{-1}; explicit Fd(int fd=-1):value(fd){} ~Fd(){Close();} void Close(){if(value>=0){close(value);value=-1;}} Fd(const Fd&)=delete; Fd& operator=(const Fd&)=delete; };
} // namespace

bool PosixFileBackupArchive::ValidRelativePath(const std::string& path) {
    if (path.empty() || path.size()>4096 || path.front()=='/' || path.back()=='/') return false;
    std::size_t start=0;
    while(start<path.size()) {
        const auto end=path.find('/',start);
        const auto part=path.substr(start,end==std::string::npos?std::string::npos:end-start);
        if(!SafeComponent(part)) return false;
        if(end==std::string::npos) break;
        start=end+1;
    }
    return true;
}
core::Result<int> PosixFileBackupArchive::OpenParent(
    int root_fd,const std::string& path,std::string* leaf,bool create) {
    if(!ValidRelativePath(path)||!leaf) return core::Result<int>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Relative archive path is invalid."));
    int current=dup(root_fd);
    if(current<0) return core::Result<int>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Duplicate archive directory failed."));
    std::size_t start=0;
    while(true) {
        const auto end=path.find('/',start);
        const auto part=path.substr(start,end==std::string::npos?std::string::npos:end-start);
        if(end==std::string::npos) { *leaf=part; return core::Result<int>::Success(current); }
        if(create && mkdirat(current,part.c_str(),0700)!=0 && errno!=EEXIST) {
            close(current); return core::Result<int>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Create archive subdirectory failed."));
        }
        const int next=openat(current,part.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        close(current);
        if(next<0) return core::Result<int>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Open archive subdirectory failed."));
        current=next; start=end+1;
    }
}
bool PosixFileBackupArchive::RemoveTree(int fd) {
    const int copy=dup(fd); if(copy<0) return false;
    DIR* dir=fdopendir(copy); if(!dir){close(copy);return false;}
    bool ok=true; errno=0;
    while(auto* item=readdir(dir)) {
        std::string name(item->d_name); if(name=="."||name=="..") continue;
        struct stat st{};
        if(fstatat(fd,name.c_str(),&st,AT_SYMLINK_NOFOLLOW)!=0){ok=false;break;}
        if(S_ISDIR(st.st_mode)) {
            int child=openat(fd,name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
            if(child<0){ok=false;break;}
            const bool removed=RemoveTree(child); close(child);
            if(!removed || unlinkat(fd,name.c_str(),AT_REMOVEDIR)!=0){ok=false;break;}
        } else if(S_ISREG(st.st_mode)) {
            if(unlinkat(fd,name.c_str(),0)!=0){ok=false;break;}
        } else { errno=ELOOP; ok=false; break; }
    }
    if(errno!=0) ok=false;
    closedir(dir); return ok;
}

core::Result<std::string> PosixFileBackupArchive::Begin(const std::string& destination) {
    if(destination.empty()||destination.size()>512) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Destination reference is invalid."));
    auto token=tokens_.GenerateToken(); if(!token.ok()) return core::Result<std::string>::Failure(token.error());
    if(!SafeToken(token.value())) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Archive token is malformed."));
    auto opened=locations_.OpenDestinationDirectory(destination); if(!opened.ok()) return core::Result<std::string>::Failure(opened.error());
    Fd root(opened.value()); struct stat st{};
    if(root.value<0||fstat(root.value,&st)!=0||!S_ISDIR(st.st_mode)) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Destination is not an opened directory."));
    const std::string txn="filetxn-"+token.value(), stage=".adamz-file-tmp-"+token.value();
    if(mkdirat(root.value,stage.c_str(),0700)!=0) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kIoFailure,"Create file backup staging directory failed."));
    int stagefd=openat(root.value,stage.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(stagefd<0){unlinkat(root.value,stage.c_str(),AT_REMOVEDIR);return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kIoFailure,"Open file backup staging directory failed."));}
    Fd stage_dir(stagefd);
    if(mkdirat(stage_dir.value,"payload",0700)!=0 || fsync(stage_dir.value)!=0 || fsync(root.value)!=0) {
        (void)RemoveTree(stage_dir.value);
        stage_dir.Close();
        (void)unlinkat(root.value,stage.c_str(),AT_REMOVEDIR);
        return core::Result<std::string>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Initialize file backup staging failed."));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    transactions_.emplace(txn,Transaction{destination,stage,"FileBackup-"+token.value(),{},{}});
    return core::Result<std::string>::Success(txn);
}

core::Result<bool> PosixFileBackupArchive::AddEntry(
    const std::string& txn,const FileBackupRecord& entry) {
    if(!ValidRelativePath(entry.relative_path)) return core::Result<bool>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Archive entry path is unsafe."));
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=transactions_.find(txn); if(it==transactions_.end()) return core::Result<bool>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Archive transaction is unknown."));
    if(it->second.entries.size()>=kEntryLimit||it->second.entries.count(entry.relative_path))
        return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kInvalidArgument,"Duplicate or excessive archive entry."));
    auto root=locations_.OpenDestinationDirectory(it->second.destination_reference);
    if(!root.ok()) return core::Result<bool>::Failure(root.error()); Fd rootfd(root.value());
    int stage=openat(rootfd.value,it->second.staging_name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(stage<0) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Open staging directory failed."));
    Fd stagedir(stage);
    if(entry.type==FileBackupEntryType::kDirectory) {
        std::string leaf; auto parent=OpenParent(stagedir.value,"payload/"+entry.relative_path,&leaf,true);
        if(!parent.ok()) return core::Result<bool>::Failure(parent.error()); Fd p(parent.value());
        if(mkdirat(p.value,leaf.c_str(),0700)!=0 && errno!=EEXIST) return core::Result<bool>::Failure(
            ArchiveError(core::ErrorCode::kIoFailure,"Create archived directory failed."));
        int check=openat(p.value,leaf.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        if(check<0) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kIntegrityFailure,"Archive directory path conflicts with a non-directory."));
        close(check);
    } else {
        auto size=it->second.written_sizes.find(entry.relative_path);
        if(size==it->second.written_sizes.end()||size->second!=entry.size_bytes) return core::Result<bool>::Failure(
            ArchiveError(core::ErrorCode::kIntegrityFailure,"Archived file size does not match streamed bytes."));
    }
    it->second.entries.emplace(entry.relative_path,entry);
    return core::Result<bool>::Success(true);
}

core::Result<bool> PosixFileBackupArchive::WriteChunk(
    const std::string& txn,const std::string& path,std::uint64_t offset,
    const std::vector<std::uint8_t>& bytes) {
    if(!ValidRelativePath(path)||bytes.empty()||bytes.size()>kChunkLimit||
       offset>static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())||
       bytes.size()>static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())-offset)
        return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kInvalidArgument,"File archive chunk is invalid."));
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=transactions_.find(txn); if(it==transactions_.end()) return core::Result<bool>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Archive transaction is unknown."));
    auto root=locations_.OpenDestinationDirectory(it->second.destination_reference);
    if(!root.ok()) return core::Result<bool>::Failure(root.error()); Fd rootfd(root.value());
    int stage=openat(rootfd.value,it->second.staging_name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(stage<0) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Open staging directory failed."));
    Fd stagedir(stage);
    std::string leaf; auto parent=OpenParent(stagedir.value,"payload/"+path,&leaf,true);
    if(!parent.ok()) return core::Result<bool>::Failure(parent.error()); Fd p(parent.value());
    int flags=O_WRONLY|O_CLOEXEC|O_NOFOLLOW;
    if(offset==0) flags|=O_CREAT|O_EXCL;
    int raw=openat(p.value,leaf.c_str(),flags,0600);
    if(raw<0) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Open staged file failed."));
    Fd file(raw); struct stat st{};
    if(fstat(file.value,&st)!=0||!S_ISREG(st.st_mode)||st.st_size<0||
       static_cast<std::uint64_t>(st.st_size)!=offset) return core::Result<bool>::Failure(
        ArchiveError(core::ErrorCode::kPreconditionFailed,"File chunk offset is not contiguous."));
    std::size_t done=0;
    while(done<bytes.size()) {
        auto n=pwrite(file.value,bytes.data()+done,bytes.size()-done,static_cast<off_t>(offset+done));
        if(n<0&&errno==EINTR) continue;
        if(n<=0) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Write staged file chunk failed."));
        done+=static_cast<std::size_t>(n);
    }
    if(fsync(file.value)!=0) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Sync staged file failed."));
    it->second.written_sizes[path]=offset+bytes.size();
    return core::Result<bool>::Success(true);
}

core::Result<bool> PosixFileBackupArchive::VerifyStagedFile(int root_fd,const FileBackupRecord& entry) {
    std::string leaf; auto parent=OpenParent(root_fd,"payload/"+entry.relative_path,&leaf,false);
    if(!parent.ok()) return core::Result<bool>::Failure(parent.error()); Fd p(parent.value());
    int raw=openat(p.value,leaf.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(raw<0) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Open staged file for verification failed."));
    Fd file(raw); struct stat st{};
    if(fstat(file.value,&st)!=0||!S_ISREG(st.st_mode)||st.st_size<0||
       static_cast<std::uint64_t>(st.st_size)!=entry.size_bytes) return core::Result<bool>::Failure(
        ArchiveError(core::ErrorCode::kIntegrityFailure,"Staged file size or type is invalid."));
    auto session=digests_.CreateSha256(); if(!session.ok()) return core::Result<bool>::Failure(session.error());
    if(!session.value()) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kInternalError,"Digest session is null."));
    std::vector<std::uint8_t> buf(1024U*1024U); std::uint64_t offset=0;
    while(offset<entry.size_bytes) {
        const auto amount=static_cast<std::size_t>(std::min<std::uint64_t>(buf.size(),entry.size_bytes-offset));
        std::size_t done=0;
        while(done<amount) {
            auto n=pread(file.value,buf.data()+done,amount-done,static_cast<off_t>(offset+done));
            if(n<0&&errno==EINTR) continue;
            if(n<=0) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Read staged file for verification failed."));
            done+=static_cast<std::size_t>(n);
        }
        std::vector<std::uint8_t> chunk(buf.begin(),buf.begin()+static_cast<std::ptrdiff_t>(amount));
        auto updated=session.value()->Update(chunk);
        if(!updated.ok()||!updated.value()) return core::Result<bool>::Failure(updated.ok()?
            ArchiveError(core::ErrorCode::kIntegrityFailure,"Digest update failed."):updated.error());
        offset+=amount;
    }
    auto digest=session.value()->Finish(); if(!digest.ok()) return core::Result<bool>::Failure(digest.error());
    if(digest.value()!=entry.content_digest) return core::Result<bool>::Failure(
        ArchiveError(core::ErrorCode::kIntegrityFailure,"Staged file SHA-256 does not match manifest."));
    return core::Result<bool>::Success(true);
}

core::Result<std::string> PosixFileBackupArchive::Commit(
    const std::string& txn,const FileBackupManifest& manifest) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=transactions_.find(txn); if(it==transactions_.end()) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Archive transaction is unknown."));
    if(manifest.entries.size()!=it->second.entries.size()) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kIntegrityFailure,"Manifest does not match staged entry set."));
    for(const auto& entry:manifest.entries) {
        auto found=it->second.entries.find(entry.relative_path);
        if(found==it->second.entries.end()||found->second.type!=entry.type||
           found->second.size_bytes!=entry.size_bytes||found->second.mode!=entry.mode||
           found->second.modified_time_ns!=entry.modified_time_ns||
           found->second.change_time_ns!=entry.change_time_ns||
           found->second.content_digest!=entry.content_digest)
            return core::Result<std::string>::Failure(ArchiveError(core::ErrorCode::kIntegrityFailure,"Manifest entry differs from staged metadata."));
    }
    auto root=locations_.OpenDestinationDirectory(it->second.destination_reference);
    if(!root.ok()) return core::Result<std::string>::Failure(root.error()); Fd rootfd(root.value());
    int stage=openat(rootfd.value,it->second.staging_name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(stage<0) return core::Result<std::string>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Open staging directory failed."));
    Fd stagedir(stage);
    int payload=openat(stagedir.value,"payload",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(payload<0) return core::Result<std::string>::Failure(ArchiveError(
        core::ErrorCode::kIntegrityFailure,"Staged payload directory is missing or unsafe."));
    Fd payloadfd(payload);
    if(fsync(payloadfd.value)!=0) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kIoFailure,"Sync staged payload directory failed."));
    for(const auto& entry:manifest.entries) {
        if(entry.type==FileBackupEntryType::kRegularFile) {
            auto verified=VerifyStagedFile(stagedir.value,entry);
            if(!verified.ok()||!verified.value()) return core::Result<std::string>::Failure(
                verified.ok()?ArchiveError(core::ErrorCode::kIntegrityFailure,"Staged file verification failed."):verified.error());
        } else {
            std::string leaf;
            auto parent=OpenParent(stagedir.value,"payload/"+entry.relative_path,&leaf,false);
            if(!parent.ok()) return core::Result<std::string>::Failure(parent.error());
            Fd parentfd(parent.value());
            int child=openat(parentfd.value,leaf.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
            if(child<0) return core::Result<std::string>::Failure(ArchiveError(
                core::ErrorCode::kIntegrityFailure,"Staged directory is missing or unsafe."));
            Fd childfd(child);
            if(fsync(childfd.value)!=0 || fsync(parentfd.value)!=0) return core::Result<std::string>::Failure(
                ArchiveError(core::ErrorCode::kIoFailure,"Sync staged directory metadata failed."));
        }
    }
    auto encoded=Encode(manifest); if(!encoded.ok()) return core::Result<std::string>::Failure(encoded.error());
    int mf=openat(stagedir.value,"manifest.tmp",O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if(mf<0) return core::Result<std::string>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Create file backup manifest failed."));
    Fd manifestfd(mf);
    if(!WriteAll(manifestfd.value,encoded.value().data(),encoded.value().size())||fsync(manifestfd.value)!=0)
        return core::Result<std::string>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Write or sync file backup manifest failed."));
    manifestfd.Close();
    if(renameat(stagedir.value,"manifest.tmp",stagedir.value,"manifest.bin")!=0||fsync(stagedir.value)!=0)
        return core::Result<std::string>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Publish file backup manifest failed."));
    const std::string destination=it->second.destination_reference;
    const std::string final_name=it->second.final_name;
    const std::string stage_name=it->second.staging_name;
    if(renameat(rootfd.value,stage_name.c_str(),rootfd.value,final_name.c_str())!=0)
        return core::Result<std::string>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Publish file backup directory failed."));
    transactions_.erase(it);
    if(fsync(rootfd.value)!=0) return core::Result<std::string>::Failure(
        {core::ErrorCode::kRecoveryRequired,"File backup was published but destination directory sync failed.","posix-file-backup-archive",false,true});
    auto reference=locations_.MakeBackupReference(destination,final_name);
    if(!reference.ok()) return core::Result<std::string>::Failure(
        {core::ErrorCode::kRecoveryRequired,"Backup committed but opaque reference creation failed.","posix-file-backup-archive",false,true});
    return reference;
}

core::Result<bool> PosixFileBackupArchive::Abort(const std::string& txn) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=transactions_.find(txn); if(it==transactions_.end()) return core::Result<bool>::Success(true);
    auto root=locations_.OpenDestinationDirectory(it->second.destination_reference);
    if(!root.ok()) return core::Result<bool>::Failure(root.error()); Fd rootfd(root.value());
    int stage=openat(rootfd.value,it->second.staging_name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(stage<0) {
        if(errno==ENOENT){transactions_.erase(it);return core::Result<bool>::Success(true);}
        return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kRecoveryRequired,"Could not safely open staged archive for abort."));
    }
    Fd stagedir(stage);
    if(!RemoveTree(stagedir.value)) return core::Result<bool>::Failure(ArchiveError(
        core::ErrorCode::kRecoveryRequired,"Staged archive contains unsafe or unremovable entries."));
    stagedir.Close();
    if(unlinkat(rootfd.value,it->second.staging_name.c_str(),AT_REMOVEDIR)!=0||fsync(rootfd.value)!=0)
        return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kRecoveryRequired,"Could not remove staged archive."));
    transactions_.erase(it);
    return core::Result<bool>::Success(true);
}
} // namespace adamz::backup
