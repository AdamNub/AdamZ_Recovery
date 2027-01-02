#include "adamz/security/posix_audit_sink.h"

#include <cstdlib>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

using namespace adamz::security;
namespace {
void Check(bool value,const char* message){
    if(!value){std::cerr<<"FAIL: "<<message<<'\n';std::exit(1);}
}
class Directory final:public IAuditDirectoryProvider{
public:
    explicit Directory(std::string path):path_(std::move(path)){}
    int OpenAuditDirectory() override {
        return open(path_.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    }
    std::string path_;
};
class FixedClock final : public IAuditClock {
public:
    std::uint64_t NowSeconds() const override { return 5678; }
};
AuditEvent Event(std::uint64_t sequence){
    return {sequence,1234,"core","operation.request","partition:boot",
            "pending","request_received"};
}
std::string MakeDirectory() {
    char path[]="/tmp/adamz-audit-XXXXXX";
    char* dir=mkdtemp(path);
    Check(dir!=nullptr,"create temporary directory");
    return dir;
}
void RemoveDirectory(const std::string& path) {
    unlink((path+"/audit.bin").c_str());
    unlink((path+"/target.bin").c_str());
    rmdir(path.c_str());
}
void TestRestartAndTornTail() {
    const auto path=MakeDirectory();Directory provider(path);
    {
        PosixAuditSink sink(provider);
        Check(sink.Initialize(),"initialize empty audit log");
        Check(sink.Append(Event(1)),"append first event");
        Check(sink.Append(Event(2)),"append second event");
    }
    {
        PosixAuditSink restarted(provider);
        Check(restarted.Initialize(),"restart scans existing records");
        Check(restarted.Append(Event(3)),"sequence continues after restart");
    }
    {
        int d=open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        Check(d>=0,"open test directory");
        int fd=openat(d,"audit.bin",O_WRONLY|O_APPEND|O_CLOEXEC);
        Check(fd>=0,"open audit file");
        const char torn[]="AZ";
        Check(write(fd,torn,sizeof(torn))==sizeof(torn),"inject torn tail");
        close(fd);close(d);
    }
    PosixAuditSink damaged(provider);
    Check(!damaged.Initialize(),"torn tail rejected without truncation");
    RemoveDirectory(path);
}
void TestStaleWriterCannotAppendDuplicateSequence() {
    const auto path=MakeDirectory();Directory provider(path);
    PosixAuditSink first(provider),second(provider);
    Check(first.Initialize()&&second.Initialize(),"initialize independent writers");
    Check(first.Append(Event(1)),"first writer appends sequence one");
    Check(!second.Append(Event(1)),"stale writer cannot duplicate sequence one");
    Check(second.Initialize(),"stale writer can rescan after rejection");
    Check(second.Append(Event(2)),"resynchronized writer appends sequence two");
    RemoveDirectory(path);
}
void TestSecurityAuditLogResumesDurableSequence() {
    const auto path=MakeDirectory();Directory provider(path);FixedClock clock;
    {
        PosixAuditSink sink(provider);
        Check(sink.Initialize(),"initialize durable audit logger");
        SecurityAuditLog log(sink,clock);
        Check(log.Record("core","operation.request","partition:boot","pending","request_received"),
              "first logger records event");
        Check(log.Record("core","operation.submit","partition:boot","allow","policy_passed"),
              "first logger records second event");
    }
    {
        PosixAuditSink restarted(provider);
        Check(restarted.Initialize(),"reinitialize durable audit sink");
        SecurityAuditLog resumed(restarted,clock);
        Check(resumed.Record("core","operation.complete","partition:boot","success","verified"),
              "new logger resumes durable sequence after restart");
        Check(restarted.Append(Event(4)),
              "durable sequence advances after resumed logger write");
    }
    {
        PosixAuditSink first(provider),second(provider);
        Check(first.Initialize()&&second.Initialize(),"initialize independent audit loggers");
        SecurityAuditLog first_log(first,clock),second_log(second,clock);
        Check(first_log.Record("core","writer.one","partition:boot","allow","test"),
              "first independent logger writes");
        Check(second_log.Record("core","writer.two","partition:boot","allow","test"),
              "second independent logger resynchronizes and writes");
    }
    RemoveDirectory(path);
}

void TestCorruptChecksumRejected() {
    const auto path=MakeDirectory();Directory provider(path);
    {
        PosixAuditSink sink(provider);
        Check(sink.Initialize()&&sink.Append(Event(1)),"create record for checksum test");
    }
    const auto file=path+"/audit.bin";
    int fd=open(file.c_str(),O_RDWR|O_CLOEXEC);
    Check(fd>=0,"open record for checksum mutation");
    struct stat st{};Check(fstat(fd,&st)==0&&st.st_size>0,"stat record");
    std::uint8_t byte=0;
    Check(pread(fd,&byte,1,st.st_size-1)==1,"read checksum byte");
    byte^=0x80;
    Check(pwrite(fd,&byte,1,st.st_size-1)==1,"corrupt checksum byte");
    close(fd);
    PosixAuditSink damaged(provider);
    Check(!damaged.Initialize(),"corrupt checksum rejected");
    RemoveDirectory(path);
}
void TestUnsafePermissionsRejected() {
    const auto path=MakeDirectory();Directory provider(path);
    {
        PosixAuditSink sink(provider);
        Check(sink.Initialize()&&sink.Append(Event(1)),"create record for mode test");
    }
    Check(chmod((path+"/audit.bin").c_str(),0644)==0,"change audit file permissions");
    PosixAuditSink unsafe(provider);
    Check(!unsafe.Initialize(),"group/world-readable audit file rejected");
    RemoveDirectory(path);
}
void TestSymlinkRejected() {
    const auto path=MakeDirectory();Directory provider(path);
    int fd=open((path+"/target.bin").c_str(),O_CREAT|O_WRONLY|O_CLOEXEC,0600);
    Check(fd>=0,"create symlink target");close(fd);
    Check(symlink((path+"/target.bin").c_str(),(path+"/audit.bin").c_str())==0,
          "create audit symlink");
    PosixAuditSink unsafe(provider);
    Check(!unsafe.Initialize(),"audit symlink rejected");
    RemoveDirectory(path);
}

void TestHardLinkedAuditFileRejected() {
    const auto path=MakeDirectory();Directory provider(path);
    int fd=open((path+"/target.bin").c_str(),O_CREAT|O_WRONLY|O_CLOEXEC,0600);
    Check(fd>=0,"create hardlink target");close(fd);
    Check(link((path+"/target.bin").c_str(),(path+"/audit.bin").c_str())==0,
          "create audit hardlink");
    PosixAuditSink unsafe(provider);
    Check(!unsafe.Initialize(),"audit file with multiple hard links rejected");
    RemoveDirectory(path);
}
void TestWritableAuditDirectoryRejected() {
    const auto path=MakeDirectory();Directory provider(path);
    Check(chmod(path.c_str(),0777)==0,"make audit directory writable");
    PosixAuditSink unsafe(provider);
    Check(!unsafe.Initialize(),"group/world-writable audit directory rejected");
    Check(chmod(path.c_str(),0700)==0,"restore audit directory permissions");
    RemoveDirectory(path);
}

}
int main(){
    TestRestartAndTornTail();
    TestStaleWriterCannotAppendDuplicateSequence();
    TestSecurityAuditLogResumesDurableSequence();
    TestCorruptChecksumRejected();
    TestUnsafePermissionsRejected();
    TestSymlinkRejected();
    TestHardLinkedAuditFileRejected();
    TestWritableAuditDirectoryRejected();
    std::cout<<"All POSIX audit sink tests passed\n";
    return 0;
}
