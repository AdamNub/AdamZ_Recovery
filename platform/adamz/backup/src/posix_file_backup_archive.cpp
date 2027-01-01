#include "adamz/backup/posix_file_backup_archive.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstring>
#include <limits>
#include <iterator>
#include <map>
#include <new>
#include <set>
#include <utility>

namespace adamz::backup {
namespace {
struct ScopedDir {
    explicit ScopedDir(DIR* stream = nullptr) noexcept : directory_(stream) {}
    ~ScopedDir() { Close(); }
    ScopedDir(const ScopedDir&) = delete;
    ScopedDir& operator=(const ScopedDir&) = delete;
    DIR* get() const noexcept { return directory_; }
    void Close() noexcept { if (directory_ != nullptr) { closedir(directory_); directory_ = nullptr; } }
private:
    DIR* directory_{nullptr};
};

constexpr std::uint32_t kChunkLimit = 1024U * 1024U;
constexpr std::size_t kManifestLimit = 32U * 1024U * 1024U;
constexpr std::size_t kEntryLimit = 100000;
core::Error ArchiveError(core::ErrorCode code, const std::string& message) {
    return {code, message, "posix-file-backup-archive", code == core::ErrorCode::kIoFailure, false};
}
bool SafeComponent(const std::string& value) {
    if (value.empty() || value == "." || value == ".." || value.size() > 255 ||
        value.back() == '.' || value.back() == ' ' ||
        value == "manifest.bin" || value == "manifest.tmp" ||
        value == ".adamz-restore.lock" ||
        value == ".adamz-restore-private" ||
        value.rfind(".adamz-restore-tmp-", 0) == 0 ||
        value.rfind(".adamz-file-tmp-", 0) == 0 ||
        value.rfind(".adamz-tmp-", 0) == 0) return false;
    for (const unsigned char c : value) {
        if (c < 0x20 || c > 0x7e || c == '/' || c == '\\' ||
            c == ':' || c == '<' || c == '>' || c == '"' ||
            c == '|' || c == '?' || c == '*') return false;
    }
    std::string stem = value.substr(0, value.find('.'));
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL")
        return false;
    if (stem.size() == 4 && (stem.rfind("COM", 0) == 0 || stem.rfind("LPT", 0) == 0) &&
        stem[3] >= '1' && stem[3] <= '9') return false;
    return true;
}
bool SafeToken(const std::string& value) {
    if (value.empty() || value.size() > 64) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}
bool SameFileVersion(const struct stat& a,const struct stat& b) {
    return a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&
        a.st_mtim.tv_sec==b.st_mtim.tv_sec&&a.st_mtim.tv_nsec==b.st_mtim.tv_nsec&&
        a.st_ctim.tv_sec==b.st_ctim.tv_sec&&a.st_ctim.tv_nsec==b.st_ctim.tv_nsec;
}
int RenameNoReplace(int old_directory, const char* old_name,
                    int new_directory, const char* new_name) {
#if defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
    return static_cast<int>(syscall(SYS_renameat2, old_directory, old_name,
                                    new_directory, new_name, RENAME_NOREPLACE));
#else
    (void)old_directory;
    (void)old_name;
    (void)new_directory;
    (void)new_name;
    errno = ENOTSUP;
    return -1;
#endif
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
    std::set<std::string> folded_paths;
    std::map<std::string, FileBackupEntryType> entry_types;
    std::uint64_t total = 0;
    for (const auto& e : m.entries) {
        std::string folded_path = e.relative_path;
        std::transform(folded_path.begin(), folded_path.end(), folded_path.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (!PosixFileBackupArchive::ValidRelativePath(e.relative_path) ||
            !paths.insert(e.relative_path).second ||
            !folded_paths.insert(folded_path).second ||
            (e.type != FileBackupEntryType::kRegularFile &&
             e.type != FileBackupEntryType::kDirectory) ||
            (e.type == FileBackupEntryType::kRegularFile &&
             (e.content_digest.size()!=64 || e.size_bytes > m.total_bytes ||
              !std::all_of(e.content_digest.begin(), e.content_digest.end(), [](unsigned char c) {
                  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
              }))) ||
            (e.type == FileBackupEntryType::kDirectory && (e.size_bytes!=0 || !e.content_digest.empty())))
            return core::Result<std::vector<std::uint8_t>>::Failure(
                ArchiveError(core::ErrorCode::kInvalidArgument, "File backup manifest entry is invalid."));
        entry_types.emplace(e.relative_path, e.type);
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
    for (const auto& entry : entry_types) {
        std::size_t slash = entry.first.rfind('/');
        while (slash != std::string::npos) {
            const std::string parent = entry.first.substr(0, slash);
            const auto found = entry_types.find(parent);
            if (found == entry_types.end() ||
                found->second != FileBackupEntryType::kDirectory) {
                return core::Result<std::vector<std::uint8_t>>::Failure(
                    ArchiveError(core::ErrorCode::kInvalidArgument,
                                 "File backup manifest parent is missing or not a directory."));
            }
            slash = parent.rfind('/');
        }
    }
    if (total != m.total_bytes) return core::Result<std::vector<std::uint8_t>>::Failure(
        ArchiveError(core::ErrorCode::kIntegrityFailure, "File backup total size does not match its entries."));
    return core::Result<std::vector<std::uint8_t>>::Success(std::move(out));
}
struct Fd { int value{-1}; explicit Fd(int fd=-1):value(fd){} ~Fd(){Close();} void Close(){if(value>=0){close(value);value=-1;}} Fd(const Fd&)=delete; Fd& operator=(const Fd&)=delete; };
bool ReadU32(const std::vector<std::uint8_t>& in, std::size_t& pos, std::uint32_t* value) {
    if (!value || pos > in.size() || in.size()-pos < 4) return false;
    *value=0; for(int i=0;i<4;++i) *value |= static_cast<std::uint32_t>(in[pos++]) << (8*i);
    return true;
}
bool ReadU64(const std::vector<std::uint8_t>& in, std::size_t& pos, std::uint64_t* value) {
    if (!value || pos > in.size() || in.size()-pos < 8) return false;
    *value=0; for(int i=0;i<8;++i) *value |= static_cast<std::uint64_t>(in[pos++]) << (8*i);
    return true;
}
bool ReadString(const std::vector<std::uint8_t>& in, std::size_t& pos,
                std::size_t maximum, std::string* value) {
    std::uint32_t size=0;
    if(!value || !ReadU32(in,pos,&size) || size>maximum || pos>in.size() || in.size()-pos<size) return false;
    value->assign(in.begin()+static_cast<std::ptrdiff_t>(pos),
                  in.begin()+static_cast<std::ptrdiff_t>(pos+size));
    pos+=size; return true;
}
core::Result<FileBackupManifest> Decode(const std::vector<std::uint8_t>& bytes) {
    static const std::uint8_t magic[8]={'A','D','A','M','Z','F','B','1'};
    if(bytes.size()<24 || bytes.size()>kManifestLimit ||
       !std::equal(std::begin(magic),std::end(magic),bytes.begin()))
        return core::Result<FileBackupManifest>::Failure(
            ArchiveError(core::ErrorCode::kIntegrityFailure,"File backup manifest header or size is invalid."));
    std::size_t pos=8; std::uint32_t version=0,count=0; std::uint64_t total=0;
    if(!ReadU32(bytes,pos,&version)||!ReadU64(bytes,pos,&total)||!ReadU32(bytes,pos,&count)||
       version!=1||count==0||count>kEntryLimit)
        return core::Result<FileBackupManifest>::Failure(
            ArchiveError(core::ErrorCode::kIntegrityFailure,"File backup manifest fields are invalid."));
    FileBackupManifest manifest; manifest.format_version=version; manifest.total_bytes=total;
    std::set<std::string> paths; std::uint64_t computed=0;
    for(std::uint32_t i=0;i<count;++i) {
        FileBackupRecord entry; std::uint8_t type=0; std::uint64_t mtime=0,ctime=0;
        if(!ReadString(bytes,pos,4096,&entry.relative_path)||pos>=bytes.size())
            return core::Result<FileBackupManifest>::Failure(
                ArchiveError(core::ErrorCode::kIntegrityFailure,"File backup manifest entry is truncated."));
        type=bytes[pos++];
        if(type>1||!ReadU64(bytes,pos,&entry.size_bytes)||
           !ReadU32(bytes,pos,&entry.mode)||!ReadU64(bytes,pos,&mtime)||
           !ReadU64(bytes,pos,&ctime)||!ReadString(bytes,pos,64,&entry.content_digest)||
           !PosixFileBackupArchive::ValidRelativePath(entry.relative_path)||
           !paths.insert(entry.relative_path).second)
            return core::Result<FileBackupManifest>::Failure(
                ArchiveError(core::ErrorCode::kIntegrityFailure,"File backup manifest entry is malformed."));
        entry.type=type==1?FileBackupEntryType::kDirectory:FileBackupEntryType::kRegularFile;
        entry.modified_time_ns=static_cast<std::int64_t>(mtime);
        entry.change_time_ns=static_cast<std::int64_t>(ctime);
        if(entry.type==FileBackupEntryType::kDirectory) {
            if(entry.size_bytes!=0||!entry.content_digest.empty())
                return core::Result<FileBackupManifest>::Failure(
                    ArchiveError(core::ErrorCode::kIntegrityFailure,"Directory manifest entry contains file data."));
        } else {
            if(entry.content_digest.size()!=64||
               !std::all_of(entry.content_digest.begin(),entry.content_digest.end(),[](unsigned char ch){
                   return (ch>='0'&&ch<='9')||(ch>='a'&&ch<='f')||(ch>='A'&&ch<='F');
               })||entry.size_bytes>std::numeric_limits<std::uint64_t>::max()-computed)
                return core::Result<FileBackupManifest>::Failure(
                    ArchiveError(core::ErrorCode::kIntegrityFailure,"File manifest digest or size is invalid."));
            computed+=entry.size_bytes;
        }
        manifest.entries.push_back(std::move(entry));
    }
    if(pos!=bytes.size()||computed!=manifest.total_bytes)
        return core::Result<FileBackupManifest>::Failure(
            ArchiveError(core::ErrorCode::kIntegrityFailure,"File backup manifest has trailing data or wrong total size."));
    auto safe_manifest = Encode(manifest);
    if (!safe_manifest.ok())
        return core::Result<FileBackupManifest>::Failure(
            ArchiveError(core::ErrorCode::kIntegrityFailure,
                         "File backup manifest violates archive/restore path invariants."));
    return core::Result<FileBackupManifest>::Success(std::move(manifest));
}
bool ReadAll(int fd,std::vector<std::uint8_t>* bytes) {
    std::size_t done=0;
    while(done<bytes->size()) {
        auto n=pread(fd,bytes->data()+done,bytes->size()-done,static_cast<off_t>(done));
        if(n<0&&errno==EINTR) continue;
        if(n<=0) return false;
        done+=static_cast<std::size_t>(n);
    }
    return true;
}

bool ValidatePayloadTree(
    int directory_fd, const std::string& prefix,
    const std::map<std::string, FileBackupRecord>& expected,
    std::set<std::string>* seen, std::size_t depth = 0) {
    if (directory_fd < 0 || seen == nullptr || depth > 64) return false;
    // dup() shares the caller's directory offset; each recursive validation
    // needs an independent stream so repeated scans see the complete tree.
    const int copy = openat(directory_fd, ".",
                            O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (copy < 0) return false;
    ScopedDir directory(fdopendir(copy));
    if (directory.get() == nullptr) {
        close(copy);
        return false;
    }
    bool valid = true;
    for (;;) {
        errno = 0;
        auto* item = readdir(directory.get());
        if (item == nullptr) {
            if (errno != 0) valid = false;
            break;
        }
        const std::string name(item->d_name);
        if (name == "." || name == "..") continue;
        const std::string relative = prefix.empty() ? name : prefix + "/" + name;
        if (!PosixFileBackupArchive::ValidRelativePath(relative)) {
            valid = false;
            break;
        }
        const auto found = expected.find(relative);
        if (found == expected.end() || !seen->insert(relative).second) {
            valid = false;
            break;
        }
        struct stat named {};
        if (fstatat(directory_fd, name.c_str(), &named, AT_SYMLINK_NOFOLLOW) != 0) {
            valid = false;
            break;
        }
        if (found->second.type == FileBackupEntryType::kDirectory) {
            if (!S_ISDIR(named.st_mode)) {
                valid = false;
                break;
            }
            Fd child(openat(directory_fd, name.c_str(),
                            O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
            struct stat opened {};
            if (child.value < 0 || fstat(child.value, &opened) != 0 ||
                !S_ISDIR(opened.st_mode) || opened.st_dev != named.st_dev ||
                opened.st_ino != named.st_ino ||
                !ValidatePayloadTree(child.value, relative, expected, seen, depth + 1)) {
                valid = false;
                break;
            }
        } else if (found->second.type == FileBackupEntryType::kRegularFile) {
            if (!S_ISREG(named.st_mode) || named.st_nlink != 1 ||
                named.st_size < 0 ||
                static_cast<std::uint64_t>(named.st_size) != found->second.size_bytes) {
                valid = false;
                break;
            }
        } else {
            valid = false;
            break;
        }
    }
    directory.Close();
    return valid;
}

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
bool PosixFileBackupArchive::RemoveTree(int fd, std::size_t depth) {
    if (depth > 64) return false;
    // Do not share fd's directory offset with a prior validation or cleanup.
    const int copy=openat(fd, ".", O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(copy<0) return false;
    ScopedDir dir(fdopendir(copy));
    if (dir.get() == nullptr) { close(copy); return false; }

    bool ok=true;
    for(;;) {
        // readdir() is the only operation whose errno determines whether the
        // enumeration ended normally. Operations below may leave errno set
        // even when a later readdir() succeeds.
        errno=0;
        dirent* item=readdir(dir.get());
        if(!item) {
            if(errno!=0) ok=false;
            break;
        }

        const std::string name(item->d_name);
        if(name=="."||name=="..") continue;

        struct stat before{};
        if(fstatat(fd,name.c_str(),&before,AT_SYMLINK_NOFOLLOW)!=0) {
            ok=false;
            break;
        }

        if(S_ISDIR(before.st_mode)) {
            const int child=openat(fd,name.c_str(),
                O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
            if(child<0) { ok=false; break; }

            struct stat opened{};
            const bool same_directory=fstat(child,&opened)==0 &&
                S_ISDIR(opened.st_mode) && before.st_dev==opened.st_dev &&
                before.st_ino==opened.st_ino;
            const bool removed=same_directory && RemoveTree(child, depth + 1);
            close(child);
            if(!removed) { ok=false; break; }

            // Confirm the name still identifies the directory we traversed
            // before removing the now-empty directory entry.
            struct stat current{};
            if(fstatat(fd,name.c_str(),&current,AT_SYMLINK_NOFOLLOW)!=0 ||
               !S_ISDIR(current.st_mode) || current.st_dev!=before.st_dev ||
               current.st_ino!=before.st_ino ||
               unlinkat(fd,name.c_str(),AT_REMOVEDIR)!=0) {
                ok=false;
                break;
            }
        } else if(S_ISREG(before.st_mode)) {
            // Refuse files whose identity changed during the inspection.
            const int file=openat(fd,name.c_str(),
                O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
            if(file<0) { ok=false; break; }
            struct stat opened{};
            const bool same_file=fstat(file,&opened)==0 &&
                S_ISREG(opened.st_mode) && before.st_dev==opened.st_dev &&
                before.st_ino==opened.st_ino;
            close(file);
            struct stat current{};
            if(!same_file ||
               fstatat(fd,name.c_str(),&current,AT_SYMLINK_NOFOLLOW)!=0 ||
               !S_ISREG(current.st_mode) || current.st_dev!=before.st_dev ||
               current.st_ino!=before.st_ino ||
               unlinkat(fd,name.c_str(),0)!=0) {
                ok=false;
                break;
            }
        } else {
            errno=ELOOP;
            ok=false;
            break;
        }
    }
    dir.Close();
    return ok;
}

core::Result<std::string> PosixFileBackupArchive::Begin(const std::string& destination) {
    if (destination.empty() || destination.size() > 1024)
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kInvalidArgument, "Destination reference is invalid."));

    core::Result<std::string> token = core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kInternalError, "Archive token generation failed."));
    try {
        token = tokens_.GenerateToken();
    } catch (const std::bad_alloc&) {
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kIoFailure, "Unable to allocate archive transaction token."));
    } catch (...) {
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kInternalError, "Archive token provider raised an exception."));
    }
    if (!token.ok()) return core::Result<std::string>::Failure(token.error());
    if (!SafeToken(token.value()))
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kInvalidArgument, "Archive token is malformed."));

    const std::string txn = "filetxn-" + token.value();
    const std::string stage = ".adamz-file-tmp-" + token.value();
    const std::string final_name = "FileBackup-" + token.value();

    std::lock_guard<std::mutex> lock(mutex_);
    if (transactions_.count(txn) != 0)
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kResourceBusy, "Archive transaction token collision detected."));

    auto opened = [&]() -> core::Result<BackupArchiveDirectoryHandle> {
        try {
            return locations_.OpenDestinationDirectoryHandle(destination);
        } catch (const std::bad_alloc&) {
            return core::Result<BackupArchiveDirectoryHandle>::Failure(ArchiveError(
                core::ErrorCode::kIoFailure,
                "Allocation failed while opening the backup destination."));
        } catch (...) {
            return core::Result<BackupArchiveDirectoryHandle>::Failure(ArchiveError(
                core::ErrorCode::kInternalError,
                "Destination provider raised an exception while opening the backup destination."));
        }
    }();
    if (!opened.ok()) return core::Result<std::string>::Failure(opened.error());
    Fd root(opened.value().fd);
    struct stat st {};
    if (root.value < 0 || fstat(root.value, &st) != 0 || !S_ISDIR(st.st_mode))
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kInvalidArgument, "Destination is not an opened directory."));

    if (mkdirat(root.value, stage.c_str(), 0700) != 0)
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kIoFailure, "Create file backup staging directory failed."));
    int stagefd = openat(root.value, stage.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (stagefd < 0) {
        if (unlinkat(root.value, stage.c_str(), AT_REMOVEDIR) != 0 ||
            fsync(root.value) != 0) {
            return core::Result<std::string>::Failure(ArchiveError(
                core::ErrorCode::kRecoveryRequired,
                "File backup staging directory could not be rolled back after open failure."));
        }
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kIoFailure, "Open file backup staging directory failed."));
    }
    Fd stage_dir(stagefd);
    const auto cleanup_stage = [&]() {
        if (!RemoveTree(stage_dir.value)) return false;
        stage_dir.Close();
        return unlinkat(root.value, stage.c_str(), AT_REMOVEDIR) == 0 &&
               fsync(root.value) == 0;
    };
    if (mkdirat(stage_dir.value, "payload", 0700) != 0 ||
        fsync(stage_dir.value) != 0 || fsync(root.value) != 0) {
        if (!cleanup_stage()) return core::Result<std::string>::Failure(ArchiveError(
            core::ErrorCode::kRecoveryRequired,
            "File backup staging initialization failed and cleanup could not be confirmed."));
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kIoFailure, "Initialize file backup staging failed."));
    }

    try {
        const auto inserted = transactions_.emplace(
            txn, Transaction{destination, stage, final_name, {}, {}});
        if (!inserted.second) {
            if (!cleanup_stage()) return core::Result<std::string>::Failure(ArchiveError(
                core::ErrorCode::kRecoveryRequired,
                "File backup transaction collision occurred and staging cleanup could not be confirmed."));
            return core::Result<std::string>::Failure(
                ArchiveError(core::ErrorCode::kResourceBusy, "Archive transaction token collision detected."));
        }
    } catch (const std::bad_alloc&) {
        if (!cleanup_stage()) return core::Result<std::string>::Failure(ArchiveError(
            core::ErrorCode::kRecoveryRequired,
            "Transaction registration failed and staging cleanup could not be confirmed."));
        return core::Result<std::string>::Failure(
            ArchiveError(core::ErrorCode::kIoFailure, "Unable to register archive transaction."));
    }
    return core::Result<std::string>::Success(txn);
}

core::Result<bool> PosixFileBackupArchive::AddEntry(
    const std::string& txn,const FileBackupRecord& entry) {
    if(!ValidRelativePath(entry.relative_path)) return core::Result<bool>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Archive entry path is unsafe."));
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=transactions_.find(txn); if(it==transactions_.end()) return core::Result<bool>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Archive transaction is unknown."));
    if(it->second.failed) return core::Result<bool>::Failure(ArchiveError(
        core::ErrorCode::kRecoveryRequired,"Archive transaction is poisoned and must be aborted."));
    if(it->second.entries.size()>=kEntryLimit||it->second.entries.count(entry.relative_path))
        return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kInvalidArgument,"Duplicate or excessive archive entry."));
    // From this point onward helpers may create parent directories or files.
    // Poison first so every early return after a possible side effect requires
    // Abort; a caller cannot accidentally publish untracked staging objects.
    it->second.failed = true;
    try {
        auto root=locations_.OpenDestinationDirectoryHandle(it->second.destination_reference);
        if(!root.ok()) return core::Result<bool>::Failure(root.error());
        Fd rootfd(root.value().fd);
        int stage=openat(rootfd.value,it->second.staging_name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        if(stage<0) return core::Result<bool>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Open staging directory failed."));
        Fd stagedir(stage);
        if(entry.type==FileBackupEntryType::kDirectory) {
            std::string leaf;
            auto parent=OpenParent(stagedir.value,"payload/"+entry.relative_path,&leaf,true);
            if(!parent.ok()) return core::Result<bool>::Failure(parent.error());
            Fd p(parent.value());
            if(mkdirat(p.value,leaf.c_str(),0700)!=0) {
                it->second.failed=true;
                return core::Result<bool>::Failure(ArchiveError(
                    errno==EEXIST?core::ErrorCode::kPreconditionFailed:core::ErrorCode::kIoFailure,
                    "Create archived directory failed or collided with an existing entry; transaction must be aborted."));
            }
            int check=openat(p.value,leaf.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
            if(check<0) {
                it->second.failed=true;
                return core::Result<bool>::Failure(ArchiveError(
                    core::ErrorCode::kIntegrityFailure,"New archive directory could not be safely reopened; transaction must be aborted."));
            }
            Fd checked(check);
            struct stat directory_status{};
            if(fstat(checked.value,&directory_status)!=0||!S_ISDIR(directory_status.st_mode)||
               directory_status.st_uid!=geteuid()||(directory_status.st_mode&0777)!=0700) {
                it->second.failed=true;
                return core::Result<bool>::Failure(ArchiveError(
                    core::ErrorCode::kIntegrityFailure,"New archive directory ownership or permissions are unsafe; transaction must be aborted."));
            }
        } else if(entry.type==FileBackupEntryType::kRegularFile) {
            auto size=it->second.written_sizes.find(entry.relative_path);
            const std::uint64_t written = size == it->second.written_sizes.end() ? 0 : size->second;
            if(written!=entry.size_bytes) return core::Result<bool>::Failure(
                ArchiveError(core::ErrorCode::kIntegrityFailure,"Archived file size does not match streamed bytes."));
            if(size==it->second.written_sizes.end()) {
                std::string leaf;
                auto parent=OpenParent(stagedir.value,"payload/"+entry.relative_path,&leaf,true);
                if(!parent.ok()) return core::Result<bool>::Failure(parent.error());
                Fd p(parent.value());
                int empty=openat(p.value,leaf.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
                if(empty<0) return core::Result<bool>::Failure(
                    ArchiveError(core::ErrorCode::kIoFailure,"Create empty staged file failed."));
                Fd empty_file(empty);
                if(fsync(empty_file.value)!=0 || fsync(p.value)!=0) return core::Result<bool>::Failure(
                    ArchiveError(core::ErrorCode::kIoFailure,"Sync empty staged file or its parent directory failed."));
                it->second.written_sizes.emplace(entry.relative_path,0);
            }
        } else {
            return core::Result<bool>::Failure(ArchiveError(
                core::ErrorCode::kInvalidArgument,"Archive entry type is unsupported."));
        }
        const auto inserted=it->second.entries.emplace(entry.relative_path,entry);
        if(!inserted.second) return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kInvalidArgument,"Duplicate archive entry."));
        it->second.failed = false;
        return core::Result<bool>::Success(true);
    } catch (const std::bad_alloc&) {
        it->second.failed=true;
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kIoFailure,"Allocation failed while staging archive metadata; transaction must be aborted."));
    } catch (...) {
        it->second.failed=true;
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kInternalError,"Unexpected exception while staging archive metadata; transaction must be aborted."));
    }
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
    if (it->second.failed) return core::Result<bool>::Failure(ArchiveError(
        core::ErrorCode::kRecoveryRequired, "Archive transaction is poisoned and must be aborted."));
    auto fail = [&](core::ErrorCode code, const char* message) {
        it->second.failed = true;
        return core::Result<bool>::Failure(ArchiveError(code, message));
    };
    try {
    auto written = it->second.written_sizes.find(path);
    if (offset == 0) {
        if (written != it->second.written_sizes.end())
            return fail(core::ErrorCode::kPreconditionFailed, "File already has streamed content.");
        try {
            written = it->second.written_sizes.emplace(path, 0).first;
        } catch (const std::bad_alloc&) {
            return fail(core::ErrorCode::kIoFailure, "Unable to reserve streamed-file state.");
        }
    } else if (written == it->second.written_sizes.end() || written->second != offset) {
        return fail(core::ErrorCode::kPreconditionFailed, "File chunk offset is not contiguous.");
    }
    auto root=locations_.OpenDestinationDirectoryHandle(it->second.destination_reference);
    if(!root.ok()) return fail(root.error().code, "Open archive destination failed.");
    Fd rootfd(root.value().fd);
    int stage=openat(rootfd.value,it->second.staging_name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(stage<0) return fail(core::ErrorCode::kIoFailure,"Open staging directory failed.");
    Fd stagedir(stage);
    std::string leaf;
    auto parent=OpenParent(stagedir.value,"payload/"+path,&leaf,true);
    if(!parent.ok()) return fail(parent.error().code,"Open staged file parent failed.");
    Fd p(parent.value());
    int flags=O_WRONLY|O_CLOEXEC|O_NOFOLLOW;
    if(offset==0) flags|=O_CREAT|O_EXCL;
    int raw=openat(p.value,leaf.c_str(),flags,0600);
    if(raw<0) return fail(core::ErrorCode::kIoFailure,"Open staged file failed.");
    Fd file(raw); struct stat st{};
    if(fstat(file.value,&st)!=0||!S_ISREG(st.st_mode)||st.st_size<0||
       static_cast<std::uint64_t>(st.st_size)!=offset)
        return fail(core::ErrorCode::kPreconditionFailed,"File chunk offset is not contiguous.");
    std::size_t done=0;
    while(done<bytes.size()) {
        auto n=pwrite(file.value,bytes.data()+done,bytes.size()-done,static_cast<off_t>(offset+done));
        if(n<0&&errno==EINTR) continue;
        if(n<=0) return fail(core::ErrorCode::kIoFailure,"Write staged file chunk failed.");
        done+=static_cast<std::size_t>(n);
    }
    if(fsync(file.value)!=0) return fail(core::ErrorCode::kIoFailure,"Sync staged file failed.");
    written->second = offset + bytes.size();
    return core::Result<bool>::Success(true);
    } catch (const std::bad_alloc&) {
        it->second.failed = true;
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kRecoveryRequired,
            "Allocation failed while writing a backup chunk; transaction is poisoned and must be aborted."));
    } catch (...) {
        it->second.failed = true;
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kRecoveryRequired,
            "Unexpected failure while writing a backup chunk; transaction is poisoned and must be aborted."));
    }
}

core::Result<bool> PosixFileBackupArchive::VerifyStagedFile(
    int root_fd, const FileBackupRecord& entry) {
    if (root_fd < 0 || entry.type != FileBackupEntryType::kRegularFile ||
        entry.content_digest.size() != 64) {
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kInvalidArgument, "Staged file verification request is invalid."));
    }
    try {
        std::string leaf;
        auto parent = OpenParent(root_fd, "payload/" + entry.relative_path, &leaf, false);
        if (!parent.ok()) return core::Result<bool>::Failure(parent.error());
        Fd parent_fd(parent.value());
        const int raw = openat(parent_fd.value, leaf.c_str(),
                               O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (raw < 0) return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kIntegrityFailure, "Open staged file for verification failed."));
        Fd file(raw);
        struct stat before {};
        if (fstat(file.value, &before) != 0 || !S_ISREG(before.st_mode) ||
            before.st_nlink != 1 || before.st_size < 0 ||
            static_cast<std::uint64_t>(before.st_size) != entry.size_bytes) {
            return core::Result<bool>::Failure(ArchiveError(
                core::ErrorCode::kIntegrityFailure, "Staged file type or size differs from manifest."));
        }

        auto digest_result = digests_.CreateSha256();
        if (!digest_result.ok()) return core::Result<bool>::Failure(digest_result.error());
        auto digest = std::move(digest_result.value());
        if (!digest) return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kInternalError, "Digest provider returned no SHA-256 session."));

        std::vector<std::uint8_t> buffer;
        buffer.resize(kChunkLimit);
        std::uint64_t offset = 0;
        while (offset < entry.size_bytes) {
            const auto amount = static_cast<std::size_t>(
                std::min<std::uint64_t>(kChunkLimit, entry.size_bytes - offset));
            buffer.resize(amount);
            std::size_t done = 0;
            while (done < amount) {
                const auto n = pread(file.value, buffer.data() + done, amount - done,
                                     static_cast<off_t>(offset + done));
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) return core::Result<bool>::Failure(ArchiveError(
                    core::ErrorCode::kIoFailure, "Read staged file for verification failed."));
                done += static_cast<std::size_t>(n);
            }
            auto updated = digest->Update(buffer);
            if (!updated.ok()) return core::Result<bool>::Failure(updated.error());
            if (!updated.value()) return core::Result<bool>::Failure(ArchiveError(
                core::ErrorCode::kIntegrityFailure, "Staged file digest update was rejected."));
            offset += amount;
        }
        struct stat after {};
        if (fstat(file.value, &after) != 0 || !SameFileVersion(before, after)) {
            return core::Result<bool>::Failure(ArchiveError(
                core::ErrorCode::kPreconditionFailed, "Staged file changed during verification."));
        }
        auto finished = digest->Finish();
        if (!finished.ok()) return core::Result<bool>::Failure(finished.error());
        return core::Result<bool>::Success(finished.value() == entry.content_digest);
    } catch (const std::bad_alloc&) {
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kIoFailure, "Allocation failed while verifying staged file."));
    } catch (...) {
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kInternalError, "Unexpected exception while verifying staged file."));
    }
}

core::Result<std::string> PosixFileBackupArchive::Commit(
    const std::string& txn,const FileBackupManifest& manifest) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=transactions_.find(txn); if(it==transactions_.end()) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kInvalidArgument,"Archive transaction is unknown."));
    if(it->second.failed) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kRecoveryRequired,"Archive transaction is poisoned and must be aborted."));
    try {
    if(manifest.entries.size()!=it->second.entries.size()) return core::Result<std::string>::Failure(
        ArchiveError(core::ErrorCode::kIntegrityFailure,"Manifest does not match staged entry set."));
    std::map<std::string, FileBackupRecord> expected_payload;
    for (const auto& entry : manifest.entries) {
        if (!expected_payload.emplace(entry.relative_path, entry).second)
            return core::Result<std::string>::Failure(ArchiveError(
                core::ErrorCode::kIntegrityFailure, "Manifest contains duplicate payload paths."));
    }
    for(const auto& entry:manifest.entries) {
        auto found=it->second.entries.find(entry.relative_path);
        if(found==it->second.entries.end()||found->second.type!=entry.type||
           found->second.size_bytes!=entry.size_bytes||found->second.mode!=entry.mode||
           found->second.modified_time_ns!=entry.modified_time_ns||
           found->second.change_time_ns!=entry.change_time_ns||
           found->second.content_digest!=entry.content_digest)
            return core::Result<std::string>::Failure(ArchiveError(core::ErrorCode::kIntegrityFailure,"Manifest entry differs from staged metadata."));
    }
    auto root=locations_.OpenDestinationDirectoryHandle(it->second.destination_reference);
    if(!root.ok()) return core::Result<std::string>::Failure(root.error()); Fd rootfd(root.value().fd);
    int stage=openat(rootfd.value,it->second.staging_name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(stage<0) return core::Result<std::string>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Open staging directory failed."));
    Fd stagedir(stage);
    int payload=openat(stagedir.value,"payload",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(payload<0) return core::Result<std::string>::Failure(ArchiveError(
        core::ErrorCode::kIntegrityFailure,"Staged payload directory is missing or unsafe."));
    Fd payloadfd(payload);
    std::set<std::string> seen_payload;
    if (!ValidatePayloadTree(payloadfd.value, {}, expected_payload, &seen_payload) ||
        seen_payload.size() != expected_payload.size()) {
        return core::Result<std::string>::Failure(ArchiveError(
            core::ErrorCode::kIntegrityFailure,
            "Staged payload contains missing, extra, unsafe, or type-mismatched entries."));
    }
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
    if(RenameNoReplace(stagedir.value,"manifest.tmp",stagedir.value,"manifest.bin")!=0) {
        const auto code = errno == EEXIST ? core::ErrorCode::kIntegrityFailure :
            (errno == ENOSYS || errno == EINVAL || errno == EOPNOTSUPP || errno == ENOTSUP)
                ? core::ErrorCode::kUnsupportedCapability : core::ErrorCode::kIoFailure;
        return core::Result<std::string>::Failure(ArchiveError(
            code, "Publish file backup manifest without replacement failed."));
    }
    if (fsync(stagedir.value) != 0)
        return core::Result<std::string>::Failure(ArchiveError(
            core::ErrorCode::kIoFailure, "Sync published file backup manifest failed."));
    const std::string destination=it->second.destination_reference;
    const std::string final_name=it->second.final_name;
    const std::string stage_name=it->second.staging_name;
    if(RenameNoReplace(rootfd.value,stage_name.c_str(),rootfd.value,final_name.c_str())!=0) {
        const auto code = errno == EEXIST ? core::ErrorCode::kPreconditionFailed :
            (errno == ENOSYS || errno == EINVAL || errno == EOPNOTSUPP || errno == ENOTSUP)
                ? core::ErrorCode::kUnsupportedCapability : core::ErrorCode::kIoFailure;
        return core::Result<std::string>::Failure(ArchiveError(
            code, "Publish file backup directory without replacement failed."));
    }
    transactions_.erase(it);
    if(fsync(rootfd.value)!=0) return core::Result<std::string>::Failure(
        {core::ErrorCode::kRecoveryRequired,"File backup was published but destination directory sync failed.","posix-file-backup-archive",false,true});
    auto reference=locations_.MakeBackupReference(destination,final_name);
    if(!reference.ok() || reference.value().empty() || reference.value().size()>1024)
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "Backup committed but a valid bounded opaque reference could not be created.",
             "posix-file-backup-archive",false,true});
    return reference;
    } catch (const std::bad_alloc&) {
        auto active = transactions_.find(txn);
        if (active != transactions_.end()) active->second.failed = true;
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             active == transactions_.end()
                 ? "Allocation failed after archive publication; inspect the destination before retrying."
                 : "Allocation failed during archive commit; transaction is poisoned and must be aborted.",
             "posix-file-backup-archive", false, true});
    } catch (...) {
        auto active = transactions_.find(txn);
        if (active != transactions_.end()) active->second.failed = true;
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             active == transactions_.end()
                 ? "Unexpected failure after archive publication; inspect the destination before retrying."
                 : "Unexpected failure during archive commit; transaction is poisoned and must be aborted.",
             "posix-file-backup-archive", false, true});
    }
}

core::Result<bool> PosixFileBackupArchive::Abort(const std::string& txn) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=transactions_.find(txn);
    if(it==transactions_.end()) return core::Result<bool>::Success(true);
    try {
    auto root=locations_.OpenDestinationDirectoryHandle(it->second.destination_reference);
    if(!root.ok()) return core::Result<bool>::Failure(root.error());
    Fd rootfd(root.value().fd);
    int stage=openat(rootfd.value,it->second.staging_name.c_str(),
                     O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(stage<0) return core::Result<bool>::Failure(ArchiveError(
        core::ErrorCode::kRecoveryRequired,
        "Staged archive is missing or cannot be opened; transaction ownership needs recovery."));
    Fd stagedir(stage);
    struct stat opened_stage{}, named_stage{};
    if(fstat(stagedir.value,&opened_stage)!=0 ||
       fstatat(rootfd.value,it->second.staging_name.c_str(),
               &named_stage,AT_SYMLINK_NOFOLLOW)!=0 ||
       !S_ISDIR(named_stage.st_mode) ||
       opened_stage.st_dev!=named_stage.st_dev ||
       opened_stage.st_ino!=named_stage.st_ino) {
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kRecoveryRequired,
            "Staging directory identity changed before abort; cleanup was stopped."));
    }
    if(!RemoveTree(stagedir.value)) return core::Result<bool>::Failure(ArchiveError(
        core::ErrorCode::kRecoveryRequired,
        "Staged archive contains unsafe or unremovable entries."));
    struct stat current_stage{};
    if(fstatat(rootfd.value,it->second.staging_name.c_str(),
               &current_stage,AT_SYMLINK_NOFOLLOW)!=0 ||
       !S_ISDIR(current_stage.st_mode) ||
       current_stage.st_dev!=opened_stage.st_dev ||
       current_stage.st_ino!=opened_stage.st_ino) {
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kRecoveryRequired,
            "Staging directory identity changed during abort; the named directory was preserved."));
    }
    stagedir.Close();
    if(unlinkat(rootfd.value,it->second.staging_name.c_str(),AT_REMOVEDIR)!=0)
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kRecoveryRequired,"Could not remove staged archive."));
    transactions_.erase(it);
    if(fsync(rootfd.value)!=0) return core::Result<bool>::Failure(ArchiveError(
        core::ErrorCode::kRecoveryRequired,
        "Staged archive was removed but destination durability could not be confirmed."));
    return core::Result<bool>::Success(true);
    } catch (const std::bad_alloc&) {
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kRecoveryRequired,
            "Allocation failed during archive cleanup; transaction state requires recovery."));
    } catch (...) {
        return core::Result<bool>::Failure(ArchiveError(
            core::ErrorCode::kRecoveryRequired,
            "Unexpected failure during archive cleanup; transaction state requires recovery."));
    }
}

core::Result<FileBackupManifest> PosixFileBackupArchive::LoadManifest(const std::string& backup_reference) {
    if(backup_reference.empty()||backup_reference.size()>1024)
        return core::Result<FileBackupManifest>::Failure(ArchiveError(core::ErrorCode::kInvalidArgument,"Backup reference is invalid."));
    auto opened=locations_.OpenBackupDirectoryHandle(backup_reference);
    if(!opened.ok()) return core::Result<FileBackupManifest>::Failure(opened.error());
    Fd directory(opened.value().fd); struct stat ds{};
    if(directory.value<0||fstat(directory.value,&ds)!=0||!S_ISDIR(ds.st_mode))
        return core::Result<FileBackupManifest>::Failure(ArchiveError(core::ErrorCode::kInvalidArgument,"Backup reference did not resolve to a directory."));
    int raw=openat(directory.value,"manifest.bin",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(raw<0) return core::Result<FileBackupManifest>::Failure(ArchiveError(core::ErrorCode::kIoFailure,"Open file backup manifest failed."));
    Fd file(raw); struct stat before{};
    if(fstat(file.value,&before)!=0||!S_ISREG(before.st_mode)||before.st_size<=0||
       static_cast<std::uint64_t>(before.st_size)>kManifestLimit)
        return core::Result<FileBackupManifest>::Failure(ArchiveError(core::ErrorCode::kIntegrityFailure,"Manifest type or size is invalid."));
    std::vector<std::uint8_t> bytes;
    try {
        bytes.resize(static_cast<std::size_t>(before.st_size));
    } catch (const std::bad_alloc&) {
        return core::Result<FileBackupManifest>::Failure(
            ArchiveError(core::ErrorCode::kIoFailure, "Unable to allocate bounded manifest buffer."));
    }
    if(!ReadAll(file.value,&bytes)) return core::Result<FileBackupManifest>::Failure(
        ArchiveError(core::ErrorCode::kIoFailure,"Read file backup manifest failed."));
    struct stat after{};
    if(fstat(file.value,&after)!=0||before.st_ino!=after.st_ino||before.st_size!=after.st_size||
       before.st_mtim.tv_sec!=after.st_mtim.tv_sec||before.st_mtim.tv_nsec!=after.st_mtim.tv_nsec||
       before.st_ctim.tv_sec!=after.st_ctim.tv_sec||before.st_ctim.tv_nsec!=after.st_ctim.tv_nsec)
        return core::Result<FileBackupManifest>::Failure(
            ArchiveError(core::ErrorCode::kPreconditionFailed,"Manifest changed while being read."));
    return Decode(bytes);
}

core::Result<std::vector<std::uint8_t>> PosixFileBackupArchive::ReadChunk(
    const std::string& backup_reference,const std::string& path,std::uint64_t offset,std::uint32_t length) {
    if(!ValidRelativePath(path)||length==0||length>kChunkLimit||
       offset>static_cast<std::uint64_t>(std::numeric_limits<off_t>::max()))
        return core::Result<std::vector<std::uint8_t>>::Failure(
            ArchiveError(core::ErrorCode::kInvalidArgument,"File archive read request is invalid."));
    auto manifest=LoadManifest(backup_reference);
    if(!manifest.ok()) return core::Result<std::vector<std::uint8_t>>::Failure(manifest.error());
    auto item=std::find_if(manifest.value().entries.begin(),manifest.value().entries.end(),
        [&](const FileBackupRecord& e){return e.relative_path==path;});
    if(item==manifest.value().entries.end()||item->type!=FileBackupEntryType::kRegularFile||
       offset>item->size_bytes||length>item->size_bytes-offset)
        return core::Result<std::vector<std::uint8_t>>::Failure(
            ArchiveError(core::ErrorCode::kInvalidArgument,"Requested file or byte range is not in the manifest."));
    auto opened=locations_.OpenBackupDirectoryHandle(backup_reference);
    if(!opened.ok()) return core::Result<std::vector<std::uint8_t>>::Failure(opened.error());
    Fd directory(opened.value().fd);
    int payload=openat(directory.value,"payload",O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(payload<0) return core::Result<std::vector<std::uint8_t>>::Failure(
        ArchiveError(core::ErrorCode::kIntegrityFailure,"Backup payload directory is missing or unsafe."));
    Fd payloadfd(payload); std::string leaf;
    auto parent=OpenParent(payloadfd.value,path,&leaf,false);
    if(!parent.ok()) return core::Result<std::vector<std::uint8_t>>::Failure(parent.error());
    Fd parentfd(parent.value());
    int raw=openat(parentfd.value,leaf.c_str(),
                    O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(raw<0) return core::Result<std::vector<std::uint8_t>>::Failure(
        ArchiveError(core::ErrorCode::kIoFailure,"Open archived file failed."));
    Fd file(raw); struct stat before{};
    if(fstat(file.value,&before)!=0||!S_ISREG(before.st_mode)||before.st_nlink!=1||before.st_size<0||
       static_cast<std::uint64_t>(before.st_size)!=item->size_bytes)
        return core::Result<std::vector<std::uint8_t>>::Failure(
            ArchiveError(core::ErrorCode::kIntegrityFailure,"Archived file size or type differs from manifest."));
    std::vector<std::uint8_t> bytes;
    try {
        bytes.resize(length);
    } catch (const std::bad_alloc&) {
        return core::Result<std::vector<std::uint8_t>>::Failure(
            ArchiveError(core::ErrorCode::kIoFailure, "Unable to allocate bounded archive read buffer."));
    }
    std::size_t done=0;
    while(done<bytes.size()) {
        auto n=pread(file.value,bytes.data()+done,bytes.size()-done,static_cast<off_t>(offset+done));
        if(n<0&&errno==EINTR) continue;
        if(n<=0) return core::Result<std::vector<std::uint8_t>>::Failure(
            ArchiveError(core::ErrorCode::kIoFailure,"Read archived file chunk failed."));
        done+=static_cast<std::size_t>(n);
    }
    struct stat after{};
    if(fstat(file.value,&after)!=0||!SameFileVersion(before,after))
        return core::Result<std::vector<std::uint8_t>>::Failure(
            ArchiveError(core::ErrorCode::kPreconditionFailed,"Archived file changed while being read."));
    return core::Result<std::vector<std::uint8_t>>::Success(std::move(bytes));
}

core::Result<std::string> PosixFileBackupArchive::DestinationReferenceForBackup(
    const std::string& backup_reference) {
    return locations_.DestinationReferenceForBackup(backup_reference);
}

core::Result<bool> PosixFileBackupArchive::Verify(const std::string& backup_reference) {
    auto manifest=LoadManifest(backup_reference);
    if(!manifest.ok()) return core::Result<bool>::Failure(manifest.error());
    for(const auto& item:manifest.value().entries) {
        if(item.type!=FileBackupEntryType::kRegularFile) continue;
        auto session=digests_.CreateSha256();
        if(!session.ok()) return core::Result<bool>::Failure(session.error());
        if(!session.value()) return core::Result<bool>::Failure(
            ArchiveError(core::ErrorCode::kInternalError,"Digest provider returned no session."));
        std::uint64_t offset=0;
        while(offset<item.size_bytes) {
            const auto amount=static_cast<std::uint32_t>(std::min<std::uint64_t>(kChunkLimit,item.size_bytes-offset));
            auto bytes=ReadChunk(backup_reference,item.relative_path,offset,amount);
            if(!bytes.ok()) return core::Result<bool>::Failure(bytes.error());
            auto updated=session.value()->Update(bytes.value());
            if(!updated.ok()||!updated.value()) return core::Result<bool>::Failure(updated.ok()?
                ArchiveError(core::ErrorCode::kIntegrityFailure,"Archive verification digest update failed."):updated.error());
            offset+=amount;
        }
        auto digest=session.value()->Finish();
        if(!digest.ok()) return core::Result<bool>::Failure(digest.error());
        if(digest.value()!=item.content_digest) return core::Result<bool>::Success(false);
    }
    return core::Result<bool>::Success(true);
}


core::Result<std::uint32_t> PosixFileBackupArchive::RecoverStaleTransactions(
    const std::string& destination_reference) {
    if(destination_reference.empty()||destination_reference.size()>1024)
        return core::Result<std::uint32_t>::Failure(
            ArchiveError(core::ErrorCode::kInvalidArgument,"Destination reference is invalid."));
    std::lock_guard<std::mutex> lock(mutex_);
    auto opened=locations_.OpenDestinationDirectoryHandle(destination_reference);
    if(!opened.ok()) return core::Result<std::uint32_t>::Failure(opened.error());
    Fd root(opened.value().fd); struct stat st{};
    if(root.value<0||fstat(root.value,&st)!=0||!S_ISDIR(st.st_mode))
        return core::Result<std::uint32_t>::Failure(
            ArchiveError(core::ErrorCode::kInvalidArgument,"Destination is not an opened directory."));
    // A fresh open file description is required: dup() would inherit a
    // possibly exhausted directory offset from an earlier recovery scan.
    int duplicate=openat(root.value, ".", O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(duplicate<0) return core::Result<std::uint32_t>::Failure(
        ArchiveError(core::ErrorCode::kIoFailure,"Duplicate destination descriptor failed."));
    ScopedDir dir(fdopendir(duplicate));
    if (dir.get() == nullptr){close(duplicate);return core::Result<std::uint32_t>::Failure(
        ArchiveError(core::ErrorCode::kIoFailure,"Enumerate destination failed."));}
    constexpr char prefix[]=".adamz-file-tmp-";
    std::uint32_t removed=0; bool failed=false; int scan_error=0;
    while(true) {
        errno=0; auto* item=readdir(dir.get());
        if(!item){scan_error=errno;break;}
        const std::string name(item->d_name);
        if(name.compare(0,sizeof(prefix)-1,prefix)!=0) continue;
        const std::string token=name.substr(sizeof(prefix)-1);
        if(!SafeToken(token)){failed=true;errno=EINVAL;break;}
        bool active=false;
        for(const auto& txn:transactions_) {
            if(txn.second.destination_reference==destination_reference&&txn.second.staging_name==name) {
                active=true;break;
            }
        }
        if(active) continue;
        struct stat entry{};
        if(fstatat(root.value,name.c_str(),&entry,AT_SYMLINK_NOFOLLOW)!=0||
           !S_ISDIR(entry.st_mode)||entry.st_uid!=geteuid()||
           (entry.st_mode&0777)!=0700) {
            failed=true;if(errno==0)errno=EPERM;break;
        }
        int stage=openat(root.value,name.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        if(stage<0){failed=true;break;}
        Fd stagedir(stage);
        struct stat opened_stage{};
        if(fstat(stagedir.value,&opened_stage)!=0||!S_ISDIR(opened_stage.st_mode)||
           opened_stage.st_dev!=entry.st_dev||opened_stage.st_ino!=entry.st_ino||
           opened_stage.st_uid!=geteuid()||(opened_stage.st_mode&0777)!=0700) {
            failed=true;errno=EPERM;break;
        }
        // The in-process mutex cannot establish that another recovery
        // process does not own this stage. Preserve orphan-looking stages
        // until cross-process transaction ownership and durable recovery
        // records are implemented.
        (void)stagedir;
        failed=true;
        errno=EBUSY;
        break;
    }
    dir.Close();
    if(scan_error!=0) failed=true;
    if(failed) return core::Result<std::uint32_t>::Failure(
        {core::ErrorCode::kRecoveryRequired,
         "File backup stale-stage recovery stopped at an unsafe or incomplete entry.",
         "posix-file-backup-archive",false,removed>0});
    if(removed>0&&fsync(root.value)!=0) return core::Result<std::uint32_t>::Failure(
        {core::ErrorCode::kRecoveryRequired,
         "Stale file backup stages were removed but destination sync failed.",
         "posix-file-backup-archive",false,true});
    return core::Result<std::uint32_t>::Success(removed);
}

} // namespace adamz::backup
