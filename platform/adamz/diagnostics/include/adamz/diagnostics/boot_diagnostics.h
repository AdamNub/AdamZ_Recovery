#pragma once

#include <cstdint>
#include <mutex>
#include <string>

namespace adamz::diagnostics {

enum class DiagnosticSeverity : std::uint8_t {
    kInfo = 0,
    kWarning = 1,
    kError = 2,
    kCritical = 3,
};

enum class DiagnosticSource : std::uint8_t {
    kRecoveryStartup = 0,
    kKernel = 1,
    kPstore = 2,
    kInit = 3,
    kMount = 4,
    kBackup = 5,
    kRestore = 6,
    kInstall = 7,
    kDevice = 8,
    kWatchdog = 9,
    kOther = 10,
};

struct BootDiagnosticEvent {
    std::uint64_t sequence{0};
    std::uint64_t timestamp_unix_seconds{0};
    std::string boot_session_id;
    DiagnosticSeverity severity{DiagnosticSeverity::kInfo};
    DiagnosticSource source{DiagnosticSource::kOther};
    std::string code;
    std::string summary;
};

// Durable implementations must enforce bounded storage, atomic append,
// restrictive permissions and integrity checks. Implementations must preserve
// record boundaries intact. Bounded implementations may evict the oldest
// complete records only when needed for a new record; they must never truncate
// a committed record. This interface deliberately does not assume that a
// writable persistent partition exists.
class IBootDiagnosticsStore {
public:
    virtual ~IBootDiagnosticsStore() = default;
    virtual bool Append(const BootDiagnosticEvent& event) = 0;
};

class IBootDiagnosticsClock {
public:
    virtual ~IBootDiagnosticsClock() = default;
    virtual std::uint64_t NowUnixSeconds() const = 0;
};

// Session-scoped, fail-closed event recorder. Payloads are deliberately
// metadata-only; callers must not place secrets or raw personal data in them.
class BootDiagnosticsRecorder final {
public:
    BootDiagnosticsRecorder(IBootDiagnosticsStore& store,
                            const IBootDiagnosticsClock& clock)
        : store_(store), clock_(clock) {}

    bool BeginSession(const std::string& boot_session_id);
    bool Record(DiagnosticSeverity severity, DiagnosticSource source,
                const std::string& code, const std::string& summary);
    bool active() const;

private:
    static bool SafeText(const std::string& value, std::size_t maximum);
    IBootDiagnosticsStore& store_;
    const IBootDiagnosticsClock& clock_;
    mutable std::mutex mutex_;
    std::string session_id_;
    std::uint64_t next_sequence_{1};
    bool active_{false};
};

}  // namespace adamz::diagnostics
