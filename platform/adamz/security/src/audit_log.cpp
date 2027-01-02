#include "adamz/security/audit_log.h"

namespace adamz::security {
bool SecurityAuditLog::SafeField(const std::string& value, std::size_t maximum) {
    if (value.empty() || value.size() > maximum) return false;
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7f) return false;
    }
    return true;
}
bool SecurityAuditLog::Record(const std::string& actor,
                              const std::string& action,
                              const std::string& target,
                              const std::string& decision,
                              const std::string& reason) {
    if (!SafeField(actor, 96) || !SafeField(action, 96) ||
        !SafeField(target, 256) || !SafeField(decision, 32) ||
        !SafeField(reason, 96)) return false;
    // Provider exceptions must be equivalent to an explicit audit failure.
    // Never let them escape the security boundary or advance the sequence.
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        AuditEvent event{next_sequence_, clock_.NowSeconds(), actor, action,
                         target, decision, reason};
        if (!sink_.Append(event)) return false;
        ++next_sequence_;
        return true;
    } catch (...) {
        return false;
    }
}
}  // namespace adamz::security
