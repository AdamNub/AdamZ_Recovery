#include "adamz/security/audit_log.h"
namespace adamz::security {
bool SecurityAuditLog::SafeField(const std::string& v, std::size_t n) {
    if(v.empty() || v.size()>n) return false;
    for(unsigned char c:v) if(c<0x20 || c==0x7f) return false;
    return true;
}
bool SecurityAuditLog::Record(const std::string& actor,const std::string& action,
 const std::string& target,const std::string& decision,const std::string& reason) {
    if(!SafeField(actor,96)||!SafeField(action,96)||!SafeField(target,256)||
       !SafeField(decision,32)||!SafeField(reason,96)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    AuditEvent e{next_sequence_,clock_.NowSeconds(),actor,action,target,decision,reason};
    if(!sink_.Append(e)) return false;
    ++next_sequence_;
    return true;
}
}  // namespace adamz::security
