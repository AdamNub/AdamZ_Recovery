#include "adamz/security/posix_audit_sink.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

using namespace adamz::security;
namespace {
void Check(bool value,const char* message){if(!value){std::cerr<<"FAIL: "<<message<<'\n';std::exit(1);}}
class Directory final:public IAuditDirectoryProvider{
public: explicit Directory(std::string path):path_(std::move(path)){}
 int OpenAuditDirectory() override{return open(path_.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);}
 std::string path_;
};
AuditEvent Event(std::uint64_t sequence){return {sequence,1234,"core","operation.request","partition:boot","pending","request_received"};}
}
int main(){
 char path[]="/tmp/adamz-audit-XXXXXX";char* dir=mkdtemp(path);Check(dir!=nullptr,"temporary directory");
 Directory provider(dir);
 {
  PosixAuditSink sink(provider);Check(sink.Initialize(),"initialize empty audit log");
  Check(sink.Append(Event(1)),"append first event");Check(sink.Append(Event(2)),"append second event");
 }
 {
  PosixAuditSink restarted(provider);Check(restarted.Initialize(),"restart scans existing records");
  Check(restarted.Append(Event(3)),"sequence continues after restart");
 }
 {
  int d=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);Check(d>=0,"open test directory");
  int f=openat(d,"audit.bin",O_WRONLY|O_APPEND|O_CLOEXEC);Check(f>=0,"open audit file");
  const char torn[]="AZ";Check(write(f,torn,sizeof(torn))==sizeof(torn),"inject torn tail");
  close(f);close(d);
 }
 {
  PosixAuditSink damaged(provider);Check(!damaged.Initialize(),"torn tail rejected without truncation");
 }
 unlink((std::string(dir)+"/audit.bin").c_str());rmdir(dir);
 std::cout<<"All POSIX audit sink tests passed\n";
}
