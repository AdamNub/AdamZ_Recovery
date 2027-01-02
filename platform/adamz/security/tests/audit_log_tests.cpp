#include "adamz/security/audit_log.h"
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace adamz::security;
namespace {
void Check(bool v,const char*m){if(!v){std::cerr<<"FAIL: "<<m<<'\n';std::exit(1);}}
class Sink final:public IAuditSink{public:std::vector<AuditEvent> events;bool fail{false};bool throw_on_append{false};
 bool Append(const AuditEvent&e)override{
  if(throw_on_append)throw std::runtime_error("injected sink exception");
  if(fail)return false;events.push_back(e);return true;
 }};
class Clock final:public IAuditClock{
public:
 bool throw_on_read{false};
 std::uint64_t NowSeconds()const override{
  if(throw_on_read)throw std::runtime_error("injected clock exception");
  return 1234;
 }
};
}
int main(){Sink s;Clock c;SecurityAuditLog log(s,c);
 Check(log.Record("core","plugin.install","plugin:sample","allow","approval_verified"),"record");
 Check(s.events.size()==1&&s.events[0].sequence==1&&s.events[0].timestamp_seconds==1234,"sequence and timestamp");
 Check(!log.Record("core","flash","token\nsecret","deny","policy"),"control characters are not only constraint");
 s.fail=true;Check(!log.Record("core","update.check","device:1","deny","sink_failure"),"sink failure propagated");
  s.fail=false;
 c.throw_on_read=true;
 Check(!log.Record("core","update.check","device:1","allow","clock_failure"),
       "clock exception fails closed");
 c.throw_on_read=false;
 s.throw_on_append=true;
 Check(!log.Record("core","update.check","device:1","allow","sink_exception"),
       "sink exception fails closed");
 s.throw_on_append=false;
 Check(log.Record("core","update.check","device:1","allow","verified"),
       "record after provider exceptions");
 Check(s.events.back().sequence==2,"sequence advances only after append");
 std::cout<<"All security audit tests passed\n";
}
