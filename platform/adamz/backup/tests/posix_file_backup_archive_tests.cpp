#include "adamz/backup/posix_file_backup_archive.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cassert>
#include <stdexcept>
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
        if (throw_open) throw std::runtime_error("injected destination-open failure");
        int fd=open(root_.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        return fd<0?core::Result<int>::Failure({core::ErrorCode::kIoFailure,"open",{},true,false}):core::Result<int>::Success(fd);
    }
    core::Result<int> OpenBackupDirectory(const std::string& reference) override {
        const std::string prefix="backup:";
        if(reference.rfind(prefix,0)!=0) return core::Result<int>::Failure(
            {core::ErrorCode::kInvalidArgument,"bad ref",{},false,false});
        const std::string name=reference.substr(prefix.size());
        if(name.empty()||name.find('/')!=std::string::npos||name=="."||name=="..")
            return core::Result<int>::Failure({core::ErrorCode::kInvalidArgument,"bad name",{},false,false});
        const std::string path=root_+"/"+name;
        int fd=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        return fd<0?core::Result<int>::Failure({core::ErrorCode::kIoFailure,"open backup",{},true,false}):
            core::Result<int>::Success(fd);
    }
    core::Result<std::string> MakeBackupReference(const std::string&,const std::string& name) override {
        if (throw_reference) throw std::runtime_error("injected reference failure");
        return core::Result<std::string>::Success("backup:"+name);
    }
    bool throw_open{false};
    bool throw_reference{false};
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
    auto case_collision_txn = archive.Begin("dest"); assert(case_collision_txn.ok());
    // A deterministic token provider must not let a second transaction alias
    // the first transaction or create an orphan staging directory.
    auto duplicate_txn = archive.Begin("dest");
    assert(!duplicate_txn.ok());
    backup::FileBackupRecord upper_dir{"Folder",backup::FileBackupEntryType::kDirectory,0,0755,1,0,{}};
    backup::FileBackupRecord lower_dir{"folder",backup::FileBackupEntryType::kDirectory,0,0755,1,0,{}};
    backup::FileBackupManifest case_collision;
    case_collision.entries = {upper_dir, lower_dir};
    assert(!archive.Commit(case_collision_txn.value(), case_collision).ok());
    assert(archive.Abort(case_collision_txn.value()).ok());

    auto prefix_collision_txn = archive.Begin("dest"); assert(prefix_collision_txn.ok());
    backup::FileBackupRecord parent_file{"node",backup::FileBackupEntryType::kRegularFile,0,0644,1,0,Digest({})};
    backup::FileBackupRecord child_file{"node/child",backup::FileBackupEntryType::kRegularFile,0,0644,1,0,Digest({})};
    backup::FileBackupManifest prefix_collision;
    prefix_collision.entries = {parent_file, child_file};
    assert(!archive.Commit(prefix_collision_txn.value(), prefix_collision).ok());
    assert(archive.Abort(prefix_collision_txn.value()).ok());

    auto directory_collision_txn=archive.Begin("dest"); assert(directory_collision_txn.ok());
    const std::string injected_directory=std::string(root)+
        "/.adamz-file-tmp-abc123/payload/Injected";
    assert(mkdir(injected_directory.c_str(),0700)==0);
    backup::FileBackupRecord injected{"Injected",backup::FileBackupEntryType::kDirectory,0,0755,1,0,{}};
    assert(!archive.AddEntry(directory_collision_txn.value(),injected).ok());
    assert(!archive.Commit(directory_collision_txn.value(),backup::FileBackupManifest{}).ok());
    assert(archive.Abort(directory_collision_txn.value()).ok());

    // Abort must refuse symlinks instead of following or deleting their
    // targets. Once the unsafe entry is removed explicitly, retrying Abort
    // must safely remove the remaining transaction-owned tree.
    auto symlink_cleanup_txn=archive.Begin("dest"); assert(symlink_cleanup_txn.ok());
    const std::string staged_payload=std::string(root)+
        "/.adamz-file-tmp-abc123/payload";
    const std::string external_target=std::string(root)+"/external-target";
    { int target=open(external_target.c_str(),O_CREAT|O_WRONLY|O_CLOEXEC,0600);
      assert(target>=0); assert(write(target,"keep",4)==4); close(target); }
    assert(symlink(external_target.c_str(),(staged_payload+"/unsafe-link").c_str())==0);
    assert(!archive.Abort(symlink_cleanup_txn.value()).ok());
    assert(access(external_target.c_str(),F_OK)==0);
    assert(unlink((staged_payload+"/unsafe-link").c_str())==0);
    assert(archive.Abort(symlink_cleanup_txn.value()).ok());
    assert(access(external_target.c_str(),F_OK)==0);
    assert(unlink(external_target.c_str())==0);

    auto poisoned_txn=archive.Begin("dest"); assert(poisoned_txn.ok());
    std::vector<std::uint8_t> partial_bytes{7,8};
    assert(archive.WriteChunk(poisoned_txn.value(),"partial.bin",0,partial_bytes).ok());
    assert(!archive.WriteChunk(poisoned_txn.value(),"partial.bin",0,partial_bytes).ok());
    backup::FileBackupManifest empty_manifest;
    assert(!archive.Commit(poisoned_txn.value(),empty_manifest).ok());
    assert(archive.Abort(poisoned_txn.value()).ok());

    auto txn=archive.Begin("dest");assert(txn.ok());
    backup::FileBackupRecord unsafe{"CON.txt",backup::FileBackupEntryType::kDirectory,0,0755,1,0,{}};
    assert(!archive.AddEntry(txn.value(), unsafe).ok());
    unsafe.relative_path = "trailing.";
    assert(!archive.AddEntry(txn.value(), unsafe).ok());
    unsafe.relative_path = ".adamz-restore.lock";
    assert(!archive.AddEntry(txn.value(), unsafe).ok());
    unsafe.relative_path = std::string({
        static_cast<char>(0xE6), static_cast<char>(0x96), static_cast<char>(0x87)});
    assert(!archive.AddEntry(txn.value(), unsafe).ok());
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
    auto loaded=archive.LoadManifest(committed.value());
    assert(loaded.ok() && loaded.value().entries.size()==2 && loaded.value().total_bytes==4);
    auto read=archive.ReadChunk(committed.value(),"Folder/data.bin",1,2);
    assert(read.ok() && read.value()==std::vector<std::uint8_t>({2,3}));
    // A raced replacement with a FIFO must fail promptly rather than block
    // the recovery process while opening an archived payload for reading.
    const std::string archived_payload=std::string(root)+
        "/FileBackup-abc123/payload/Folder/data.bin";
    assert(unlink(archived_payload.c_str())==0);
    assert(mkfifo(archived_payload.c_str(),0600)==0);
    auto fifo_read=archive.ReadChunk(committed.value(),"Folder/data.bin",0,4);
    assert(!fifo_read.ok());
    assert(unlink(archived_payload.c_str())==0);
    int restored_payload=open(archived_payload.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
    assert(restored_payload>=0);
    assert(write(restored_payload,bytes.data(),bytes.size())==static_cast<ssize_t>(bytes.size()));
    close(restored_payload);
    // Reusing a token after commit must not replace the already-published
    // backup directory, even though its final name is an existing directory.
    auto duplicate_final=archive.Begin("dest"); assert(duplicate_final.ok());
    assert(archive.AddEntry(duplicate_final.value(),dir).ok());
    assert(archive.WriteChunk(duplicate_final.value(),"Folder/data.bin",0,bytes).ok());
    assert(archive.AddEntry(duplicate_final.value(),file).ok());
    assert(!archive.Commit(duplicate_final.value(),manifest).ok());
    assert(archive.Abort(duplicate_final.value()).ok());
    auto preserved=archive.ReadChunk(committed.value(),"Folder/data.bin",0,4);
    assert(preserved.ok() && preserved.value()==bytes);
    auto verified=archive.Verify(committed.value()); assert(verified.ok() && verified.value());
    int corrupt=open((std::string(root)+"/FileBackup-abc123/payload/Folder/data.bin").c_str(),O_WRONLY|O_CLOEXEC);
    assert(corrupt>=0); const std::uint8_t bad=9; assert(pwrite(corrupt,&bad,1,0)==1); close(corrupt);
    auto corrupted=archive.Verify(committed.value()); assert(corrupted.ok() && !corrupted.value());
    int restore=open((std::string(root)+"/FileBackup-abc123/payload/Folder/data.bin").c_str(),O_WRONLY|O_CLOEXEC);
    assert(restore>=0); assert(pwrite(restore,bytes.data(),bytes.size(),0)==static_cast<ssize_t>(bytes.size())); close(restore);
    // Commit rejects staged files that share an inode with an external path.
    auto hardlink_txn=archive.Begin("dest"); assert(hardlink_txn.ok());
    assert(archive.AddEntry(hardlink_txn.value(),dir).ok());
    assert(archive.WriteChunk(hardlink_txn.value(),"Folder/data.bin",0,bytes).ok());
    assert(archive.AddEntry(hardlink_txn.value(),file).ok());
    const std::string hardlink_stage=std::string(root)+
        "/.adamz-file-tmp-abc123/payload/Folder/data.bin";
    const std::string external_hardlink=std::string(root)+"/external-hardlink-source";
    int external=open(external_hardlink.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
    assert(external>=0); assert(write(external,bytes.data(),bytes.size())==
        static_cast<ssize_t>(bytes.size())); close(external);
    assert(unlink(hardlink_stage.c_str())==0);
    assert(link(external_hardlink.c_str(),hardlink_stage.c_str())==0);
    assert(!archive.Commit(hardlink_txn.value(),manifest).ok());
    assert(archive.Abort(hardlink_txn.value()).ok());
    assert(access(external_hardlink.c_str(),F_OK)==0);
    assert(unlink(external_hardlink.c_str())==0);

    // Commit rejects payload files that are not represented in the manifest.
    auto extra_payload_txn=archive.Begin("dest"); assert(extra_payload_txn.ok());
    const std::string extra_path=std::string(root)+
        "/.adamz-file-tmp-abc123/payload/untracked.bin";
    int extra=open(extra_path.c_str(),O_CREAT|O_WRONLY|O_CLOEXEC,0600);
    assert(extra>=0); assert(write(extra,"x",1)==1); close(extra);
    assert(!archive.Commit(extra_payload_txn.value(),backup::FileBackupManifest{}).ok());
    assert(archive.Abort(extra_payload_txn.value()).ok());

    // Recursive cleanup is bounded and leaves over-deep trees for recovery.
    auto deep_txn=archive.Begin("dest"); assert(deep_txn.ok());
    std::string deep_path=std::string(root)+"/.adamz-file-tmp-abc123/payload";
    std::vector<std::string> deep_directories;
    for (int i=0;i<66;++i) {
        deep_path += "/d";
        assert(mkdir(deep_path.c_str(),0700)==0);
        deep_directories.push_back(deep_path);
    }
    auto deep_abort=archive.Abort(deep_txn.value());
    assert(!deep_abort.ok() &&
           deep_abort.error().code==core::ErrorCode::kRecoveryRequired);
    for (auto it=deep_directories.rbegin();it!=deep_directories.rend();++it)
        assert(rmdir(it->c_str())==0);
    assert(archive.Abort(deep_txn.value()).ok());

    auto active=archive.Begin("dest"); assert(active.ok());
    auto skipped=archive.RecoverStaleTransactions("dest");
    assert(skipped.ok() && skipped.value()==0);
    assert(archive.Abort(active.value()).ok());

    // A missing staging name is an uncertain transaction, not a successful abort.
    auto missing_stage=archive.Begin("dest"); assert(missing_stage.ok());
    const std::string stage_path=std::string(root)+"/.adamz-file-tmp-abc123";
    const std::string detached_path=std::string(root)+"/detached-stage";
    assert(rename(stage_path.c_str(),detached_path.c_str())==0);
    auto missing_abort=archive.Abort(missing_stage.value());
    assert(!missing_abort.ok() &&
           missing_abort.error().code==core::ErrorCode::kRecoveryRequired);
    assert(rename(detached_path.c_str(),stage_path.c_str())==0);
    assert(archive.Abort(missing_stage.value()).ok());

    const std::string orphan=std::string(root)+"/.adamz-file-tmp-orphan";
    assert(mkdir(orphan.c_str(),0700)==0);
    assert(mkdir((orphan+"/payload").c_str(),0700)==0);
    int orphan_file=open((orphan+"/payload/partial.bin").c_str(),O_CREAT|O_WRONLY|O_CLOEXEC,0600);
    assert(orphan_file>=0); const char partial[]="partial"; assert(write(orphan_file,partial,sizeof(partial))==static_cast<ssize_t>(sizeof(partial))); close(orphan_file);
    auto recovered=archive.RecoverStaleTransactions("dest");
    assert(!recovered.ok() && access(orphan.c_str(),F_OK)==0);
    const std::string unsafe_orphan=std::string(root)+"/.adamz-file-tmp-unsafe";
    assert(mkdir(unsafe_orphan.c_str(),0755)==0);
    auto rejected_orphan=archive.RecoverStaleTransactions("dest");
    assert(!rejected_orphan.ok() && access(unsafe_orphan.c_str(),F_OK)==0);
    assert(chmod(unsafe_orphan.c_str(),0700)==0);
    auto still_preserved=archive.RecoverStaleTransactions("dest");
    assert(!still_preserved.ok() && access(unsafe_orphan.c_str(),F_OK)==0);
    assert(unlink((std::string(root)+"/FileBackup-abc123/manifest.bin").c_str())==0);
    assert(unlink((std::string(root)+"/FileBackup-abc123/payload/Folder/data.bin").c_str())==0);
    assert(rmdir((std::string(root)+"/FileBackup-abc123/payload/Folder").c_str())==0);
    assert(rmdir((std::string(root)+"/FileBackup-abc123/payload").c_str())==0);
    assert(rmdir((std::string(root)+"/FileBackup-abc123").c_str())==0);
    // Recovery deliberately preserves orphan-looking stages. The test owns
    // these fixtures and removes them explicitly after asserting preservation.
    assert(unlink((orphan+"/payload/partial.bin").c_str())==0);
    assert(rmdir((orphan+"/payload").c_str())==0);
    assert(rmdir(orphan.c_str())==0);
    assert(rmdir(unsafe_orphan.c_str())==0);
    assert(rmdir(root)==0);

    // Provider exceptions during chunk writes must poison the transaction,
    // then permit an explicit safe abort once the provider recovers.
    char exception_temp[]="/tmp/adamz-file-exception-XXXXXX";
    char* exception_root=mkdtemp(exception_temp); assert(exception_root);
    Locations exception_locations(exception_root);
    Tokens exception_tokens;
    Digests exception_digests;
    backup::PosixFileBackupArchive exception_archive(
        exception_locations,exception_tokens,exception_digests);
    exception_locations.throw_open=true;
    auto thrown_begin=exception_archive.Begin("dest");
    assert(!thrown_begin.ok() &&
           thrown_begin.error().code==core::ErrorCode::kInternalError);
    exception_locations.throw_open=false;
    auto exception_txn=exception_archive.Begin("dest"); assert(exception_txn.ok());
    exception_locations.throw_open=true;
    auto thrown_chunk=exception_archive.WriteChunk(
        exception_txn.value(),"fault.bin",0,bytes);
    assert(!thrown_chunk.ok() &&
           thrown_chunk.error().code==core::ErrorCode::kRecoveryRequired);
    exception_locations.throw_open=false;
    assert(!exception_archive.Commit(exception_txn.value(),empty_manifest).ok());
    exception_locations.throw_open=true;
    auto thrown_abort=exception_archive.Abort(exception_txn.value());
    assert(!thrown_abort.ok() &&
           thrown_abort.error().code==core::ErrorCode::kRecoveryRequired);
    exception_locations.throw_open=false;
    assert(exception_archive.Abort(exception_txn.value()).ok());

    // A reference-provider exception after publication must not be reported
    // as a retryable failed backup: the published archive is preserved and
    // the caller receives recovery-required.
    auto published_txn=exception_archive.Begin("dest"); assert(published_txn.ok());
    backup::FileBackupRecord empty_file{"empty.bin",backup::FileBackupEntryType::kRegularFile,
        0,0600,1,0,Digest({})};
    assert(exception_archive.AddEntry(published_txn.value(),empty_file).ok());
    backup::FileBackupManifest empty_file_manifest;
    empty_file_manifest.entries={empty_file};
    exception_locations.throw_reference=true;
    auto reference_failure=exception_archive.Commit(
        published_txn.value(),empty_file_manifest);
    assert(!reference_failure.ok() &&
           reference_failure.error().code==core::ErrorCode::kRecoveryRequired);
    assert(access((std::string(exception_root)+"/FileBackup-abc123/manifest.bin").c_str(),F_OK)==0);
    exception_locations.throw_reference=false;
    assert(unlink((std::string(exception_root)+"/FileBackup-abc123/manifest.bin").c_str())==0);
    assert(unlink((std::string(exception_root)+"/FileBackup-abc123/payload/empty.bin").c_str())==0);
    assert(rmdir((std::string(exception_root)+"/FileBackup-abc123/payload").c_str())==0);
    assert(rmdir((std::string(exception_root)+"/FileBackup-abc123").c_str())==0);
    assert(rmdir(exception_root)==0);
    return 0;
}
