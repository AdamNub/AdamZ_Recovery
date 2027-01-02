#pragma once

#include <cstdint>
#include <mutex>
#include <string>

#include "adamz/security/audit_log.h"

namespace adamz::security {

// The trusted recovery integration supplies an already-open directory
// descriptor. It owns the location policy; callers never pass filesystem paths.
class IAuditDirectoryProvider {
public:
    virtual ~IAuditDirectoryProvider() = default;
    virtual int OpenAuditDirectory() = 0; // caller owns the returned descriptor
};

// Crash-conscious append-only POSIX sink. A partial/corrupt tail is reported as
// failure and is never truncated automatically. This is not tamper-evident.
class PosixAuditSink final : public IAuditSink {
public:
    explicit PosixAuditSink(IAuditDirectoryProvider& directories)
        : directories_(directories) {}

    bool Initialize();
    bool Append(const AuditEvent& event) override;
    bool GetNextSequence(std::uint64_t& next) override;

private:
    IAuditDirectoryProvider& directories_;
    std::mutex mutex_;
    bool initialized_{false};
    std::uint64_t next_sequence_{1};
};

}  // namespace adamz::security
