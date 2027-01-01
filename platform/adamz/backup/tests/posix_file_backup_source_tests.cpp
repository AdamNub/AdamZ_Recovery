#include "adamz/backup/posix_file_backup_source.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cassert>
#include <fstream>
#include <string>
#include <stdexcept>
#include <utility>

namespace {
using namespace adamz;
class Directories final : public storage::IStorageDirectoryProvider {
public:
    explicit Directories(std::string root) : root_(std::move(root)) {}
    core::Result<storage::StorageDirectoryHandle> OpenLocationDirectory(
        const storage::StorageLocation&) override {
        const int fd = open(root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) return core::Result<storage::StorageDirectoryHandle>::Failure(
            {core::ErrorCode::kIoFailure, "open root", {}, true, false});
        return core::Result<storage::StorageDirectoryHandle>::Success({fd, generation});
    }
    std::string root_;
    std::uint64_t generation{1};
};
class Tokens final : public storage::IStorageOpaqueTokenProvider {
public:
    core::Result<std::string> GenerateToken() override {
        return core::Result<std::string>::Success("tok-" + std::to_string(++next));
    }
    int next{0};
};
class ConstantTokens final : public storage::IStorageOpaqueTokenProvider {
public:
    core::Result<std::string> GenerateToken() override {
        return core::Result<std::string>::Success("same-token");
    }
};
class ThrowingTokens final : public storage::IStorageOpaqueTokenProvider {
public:
    core::Result<std::string> GenerateToken() override {
        throw std::runtime_error("token provider failure");
    }
};
class ThrowingDirectories final : public storage::IStorageDirectoryProvider {
public:
    core::Result<storage::StorageDirectoryHandle> OpenLocationDirectory(
        const storage::StorageLocation&) override {
        throw std::runtime_error("directory provider failure");
    }
};
}
int main() {
    char temp[]="/tmp/adamz-file-source-XXXXXX";
    char* root=mkdtemp(temp); assert(root);
    const std::string base(root);
    assert(mkdir((base+"/folder").c_str(),0700)==0);
    assert(mkdir((base+"/folder2").c_str(),0700)==0);
    {std::ofstream f(base+"/folder/data.txt");f<<"recursive-data";}
    assert(symlink("folder/data.txt",(base+"/link").c_str())==0);
    {std::ofstream lock(base+"/.adamz-restore.lock");}
    assert(mkdir((base+"/.adamz-restore-private").c_str(),0700)==0);
    assert(mkdir((base+"/.adamz-restore-tmp-stale").c_str(),0700)==0);
    assert(mkdir((base+"/.adamz-file-tmp-stale").c_str(),0700)==0);
    assert(mkdir((base+"/.adamz-tmp-stale").c_str(),0700)==0);
    Directories dirs(base); Tokens tokens;
    ThrowingDirectories throwing_directories;
    backup::PosixFileBackupSource throwing_directory_source(
        {"test","root"}, throwing_directories, tokens);
    std::string directory_provider_next;
    auto provider_failure = throwing_directory_source.ListRoot({}, &directory_provider_next);
    assert(!provider_failure.ok());
    assert(directory_provider_next.empty());

    ThrowingTokens throwing_tokens;
    backup::PosixFileBackupSource throwing_source({"test","root"}, dirs, throwing_tokens);
    std::string throwing_next;
    auto throwing_page = throwing_source.ListRoot({}, &throwing_next);
    assert(!throwing_page.ok());
    assert(throwing_next.empty());
    // Page tokens share a namespace with entry tokens. A collision must
    // reject the page without publishing any partial references.
    ConstantTokens constant_tokens;
    backup::PosixFileBackupSourceLimits collision_limits;
    collision_limits.page_entries = 1;
    backup::PosixFileBackupSource collision_source(
        {"test","root"}, dirs, constant_tokens, collision_limits);
    std::string collision_next;
    auto collision_page = collision_source.ListRoot({}, &collision_next);
    assert(!collision_page.ok());
    assert(collision_next.empty());

    Tokens bounded_tokens;
    backup::PosixFileBackupSourceLimits bounded_limits;
    bounded_limits.page_entries = 1;
    bounded_limits.max_cached_references = 1;
    backup::PosixFileBackupSource bounded_source(
        {"test","root"}, dirs, bounded_tokens, bounded_limits);
    std::string bounded_next;
    auto bounded_page = bounded_source.ListRoot({}, &bounded_next);
    assert(!bounded_page.ok());
    assert(bounded_next.empty());

    backup::PosixFileBackupSource source({"test","root"},dirs,tokens);
    std::string next;
    auto root_entries=source.ListRoot({},&next);
    assert(root_entries.ok() && root_entries.value().size()==2 && next.empty());
    const auto folder=root_entries.value().front();
    assert(folder.type==backup::FileBackupEntryType::kDirectory);
    auto children=source.ListChildren(folder.opaque_entry_id,{},&next);
    assert(children.ok() && children.value().size()==1);
    const auto file=children.value().front();
    assert(file.type==backup::FileBackupEntryType::kRegularFile && file.size_bytes==14);
    auto bytes=source.Read(file.opaque_entry_id,0,14);
    assert(bytes.ok() && std::string(bytes.value().begin(),bytes.value().end())=="recursive-data");
    auto stat=source.Stat(file.opaque_entry_id);
    assert(stat.ok() && stat.value().modified_time_ns==file.modified_time_ns);

    backup::PosixFileBackupSourceLimits paging_limits;
    paging_limits.page_entries = 1;
    backup::PosixFileBackupSource paging_source({"test","root"}, dirs, tokens, paging_limits);
    std::string paging_token;
    auto first_page = paging_source.ListRoot({}, &paging_token);
    assert(first_page.ok() && !paging_token.empty());
    const auto stale_entry_id = first_page.value().front().opaque_entry_id;
    paging_source.InvalidateMountGeneration(dirs.generation);
    assert(!paging_source.Stat(stale_entry_id).ok());
    std::string stale_next;
    assert(!paging_source.ListRoot(paging_token, &stale_next).ok());
    assert(stale_next.empty());

    dirs.generation++;
    assert(!source.Stat(file.opaque_entry_id).ok());
    source.InvalidateMountGeneration(1);
    source.InvalidateAllReferences();
    assert(unlink((base+"/link").c_str())==0);
    assert(unlink((base+"/.adamz-restore.lock").c_str())==0);
    assert(rmdir((base+"/.adamz-restore-private").c_str())==0);
    assert(rmdir((base+"/.adamz-restore-tmp-stale").c_str())==0);
    assert(rmdir((base+"/.adamz-file-tmp-stale").c_str())==0);
    assert(rmdir((base+"/.adamz-tmp-stale").c_str())==0);
    assert(unlink((base+"/folder/data.txt").c_str())==0);
    assert(rmdir((base+"/folder").c_str())==0);
    assert(rmdir((base+"/folder2").c_str())==0);
    assert(rmdir(base.c_str())==0);
    return 0;
}
