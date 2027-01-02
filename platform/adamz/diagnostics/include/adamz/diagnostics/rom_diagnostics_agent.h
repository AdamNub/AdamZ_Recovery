#pragma once

#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace adamz::diagnostics {

struct RomDiagnosticsIdentity {
    std::string rom_install_id;
    std::string rom_fingerprint;
    std::string boot_session_id;
};

class IRomDiagnosticsIdentityProvider {
public:
    virtual ~IRomDiagnosticsIdentityProvider() = default;
    // The integration must obtain install identity from a trusted install
    // workflow; a build fingerprint alone is not an installation identity.
    virtual bool ReadIdentity(RomDiagnosticsIdentity* identity) const = 0;
};

class IRomDiagnosticsClock {
public:
    virtual ~IRomDiagnosticsClock() = default;
    virtual std::uint64_t NowUnixMilliseconds() const = 0;
    virtual std::uint64_t NowMonotonicMilliseconds() const = 0;
};

// Platform-neutral lifecycle engine for the installed-ROM producer. Android
// Android init, logcat, tombstone and SELinux adapters remain outside this
// class. Payloads are sensitive diagnostic material: callers must restrict
// capture sources, keep spool files private and apply reviewed redaction before
// any user-visible display or export.
class RomDiagnosticsAgent final {
public:
    RomDiagnosticsAgent(PosixRomDiagnosticSpool& spool,
                        const IRomDiagnosticsIdentityProvider& identity,
                        const IRomDiagnosticsClock& clock);

    bool StartBootAttempt();
    bool RecordBootComplete();
    bool RecordBootFailure(const std::vector<std::uint8_t>& evidence);
    bool RecordCapture(RomDiagnosticRecordType type, const std::string& source,
                       const std::vector<std::uint8_t>& payload);
    bool active() const;
    std::uint64_t next_sequence() const;

private:
    bool AppendLocked(RomDiagnosticRecordType type, const std::string& source,
                      const std::vector<std::uint8_t>& payload);

    PosixRomDiagnosticSpool& spool_;
    const IRomDiagnosticsIdentityProvider& identity_provider_;
    const IRomDiagnosticsClock& clock_;
    mutable std::mutex mutex_;
    RomDiagnosticsIdentity identity_;
    std::uint64_t next_sequence_{1};
    bool started_{false};
    bool active_{false};
    bool boot_failed_{false};
};

}  // namespace adamz::diagnostics
