#pragma once
#include <cstdint>
#include <mutex>
#include <string>
namespace adamz::security {
struct AuditEvent {
    std::uint64_t sequence{0};
    std::uint64_t timestamp_seconds{0};
    std::string actor_id;
    std::string action;
    std::string target_reference;
    std::string decision;
    std::string reason_code;
};
class IAuditSink {
public:
    virtual ~IAuditSink() = default;
    virtual bool Append(const AuditEvent& event) = 0;
    // Persistent sinks may report their durable next sequence on every write,
    // allowing a new logger instance or a stale concurrent writer to resync.
    // Volatile/test sinks can retain the logger-local sequence by returning false.
    virtual bool GetNextSequence(std::uint64_t& next) {
        (void)next;
        return false;
    }
};
class IAuditClock {
public:
    virtual ~IAuditClock() = default;
    virtual std::uint64_t NowSeconds() const = 0;
};
// Emits bounded structured metadata only. Callers must never put credentials,
// private keys, tokens, raw file contents or plaintext secrets in an event.
class SecurityAuditLog final {
public:
    explicit SecurityAuditLog(IAuditSink& sink, const IAuditClock& clock)
        : sink_(sink), clock_(clock) {}
    bool Record(const std::string& actor, const std::string& action,
                const std::string& target, const std::string& decision,
                const std::string& reason);
private:
    static bool SafeField(const std::string& value, std::size_t maximum);
    IAuditSink& sink_;
    const IAuditClock& clock_;
    std::mutex mutex_;
    std::uint64_t next_sequence_{1};
};
}  // namespace adamz::security
