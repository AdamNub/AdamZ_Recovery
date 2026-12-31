#include "adamz/backup/posix_file_backup_archive.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cassert>
#include <cstdlib>
#include <utility>
#include <string>
#include <vector>

namespace {
using namespace adamz;
class Locations final : public backup::IBackupArchiveLocationProvider {
public:
    explicit Locations(std::string root):root_(std::move(root)){}
    core::Result<int> OpenDestinationDirectory(const std::string&) override {
        int fd=open(root_.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        return fd<0?core::Result<int>::Failure({core::ErrorCode::kIoFailure,"open",{},true,false}):core::Result<int>::Success(fd);
    }
    core::Result<int> OpenBackupDirectory(const std::string&) override {
        return core::Result<int>::Failure({core::ErrorCode::kUnsupportedCapability,"unused",{},false,false});
    }
    core::Result<std::string> MakeBackupReference(const std::string&,const std::string& name) override {
        return core::Result<std::string>::Success("backup:"+name);
    }
    std::string root_;
};
class Tokens final : public backup::IBackupArchiveTokenProvider {
public: core::Result<std::string> GenerateToken() override {return core::Result<std::string>::Success("abc123");}
};
class Hash final : public backup::IBackupDigestSession {
public:
    std::uint64_t v{1469598103934665603ULL};
    core::Result<bool> Update(const std::vector<std::uint8_t>& b) override {for(auto x:b){v^=x;v*=1099511628211ULL;}return core::Result<bool>::Success(true);}
    core::Result<std::string> Finish() override {std::string s(64,'0');for(int i=0;i<16;++i)s[63-i]="0123456789abcdef"[(v>>(i*4))&15];return core::Result<std::string>::Success(s);}
};
class Digests final : public backup::IBackupDigestProvider {
public: core::Result<std::unique_ptr<backup::IBackupDigestSession>> CreateSha256() override {
    std::unique_ptr<backup::IBackupDigestSession> p(new Hash());return core::Result<std::unique_ptr<backup::IBackupDigestSession>>::Success(std::move(p));}
};
std::string Digest(const std::vector<std::uint8_t>& b){Hash h;h.Update(b);return h.Finish().value();}
}
int main(){
    char temp[]="/tmp/adamz-file-archive-XXXXXX";char* root=mkdtemp(temp);assert(root);
    Locations loc(root);Tokens tokens;Digests digests;
    backup::PosixFileBackupArchive archive(loc,tokens,digests);
    auto txn=archive.Begin("dest");assert(txn.ok());
    backup::FileBackupRecord dir{"Folder",backup::FileBackupEntryType::kDirectory,0,0755,1,0,{}};
    assert(archive.AddEntry(txn.value(),dir).ok());
    std::vector<std::uint8_t> bytes{1,2,3,4};
    assert(archive.WriteChunk(txn.value(),"Folder/data.bin",0,bytes).ok());
    backup::FileBackupRecord file{"Folder/data.bin",backup::FileBackupEntryType::kRegularFile,4,0644,2,0,Digest(bytes)};
    assert(archive.AddEntry(txn.value(),file).ok());
    backup::FileBackupManifest manifest;manifest.entries={dir,file};manifest.total_bytes=4;
    auto committed=archive.Commit(txn.value(),manifest);assert(committed.ok());
    assert(access((std::string(root)+"/FileBackup-abc123/payload/Folder/data.bin").c_str(),F_OK)==0);
    assert(access((std::string(root)+"/FileBackup-abc123/manifest.bin").c_str(),F_OK)==0);
    assert(unlink((std::string(root)+"/FileBackup-abc123/manifest.bin").c_str())==0);
    assert(unlink((std::string(root)+"/FileBackup-abc123/payload/Folder/data.bin").c_str())==0);
    assert(rmdir((std::string(root)+"/FileBackup-abc123/payload/Folder").c_str())==0);
    assert(rmdir((std::string(root)+"/FileBackup-abc123/payload").c_str())==0);
    assert(rmdir((std::string(root)+"/FileBackup-abc123").c_str())==0);
    assert(rmdir(root)==0);
    return 0;
}
