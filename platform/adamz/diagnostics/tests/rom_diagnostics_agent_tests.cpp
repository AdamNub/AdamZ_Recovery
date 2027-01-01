#include "adamz/diagnostics/rom_diagnostics_agent.h"

#include <cassert>
#include <cstdlib>
#include <string>
#include <utility>
#include <sys/stat.h>
#include <unistd.h>

namespace {
class Identity final : public adamz::diagnostics::IRomDiagnosticsIdentityProvider {
public:
    bool ReadIdentity(adamz::diagnostics::RomDiagnosticsIdentity* out) const override {
        if (out == nullptr) return false;
        out->rom_install_id = "install-test";
        out->rom_fingerprint = "test/device:15/BUILD/userdebug";
        out->boot_session_id = "12345678-1234-1234-1234-123456789abc";
        return true;
    }
};
class Clock final : public adamz::diagnostics::IRomDiagnosticsClock {
public:
    std::uint64_t NowUnixMilliseconds() const override { return 1700000000000ULL; }
    std::uint64_t NowMonotonicMilliseconds() const override { return 9876; }
};
}

int main() {
    using namespace adamz::diagnostics;
    char path[] = "/tmp/adamz-rom-agent-XXXXXX";
    char* directory = mkdtemp(path);
    assert(directory != nullptr);
    assert(chmod(directory, 0700) == 0);

    PosixRomDiagnosticSpool spool(directory);
    Identity identity;
    Clock clock;
    RomDiagnosticsAgent agent(spool, identity, clock);
    assert(agent.StartBootAttempt());
    assert(agent.active());
    assert(agent.next_sequence() == 2);
    assert(agent.RecordCapture(RomDiagnosticRecordType::kLogSnapshot,
                               "logcat-main", {'l', 'o', 'g'}));
    assert(agent.next_sequence() == 3);
    assert(agent.RecordBootComplete());
    assert(!agent.active());
    assert(!agent.RecordCapture(RomDiagnosticRecordType::kTombstone,
                                "tombstone", {'x'}));

    std::vector<RomDiagnosticRecord> records;
    assert(spool.ReadAll(&records));
    assert(records.size() == 3);
    assert(records[0].type == RomDiagnosticRecordType::kBootStart);
    assert(records[1].type == RomDiagnosticRecordType::kLogSnapshot);
    assert(records[2].type == RomDiagnosticRecordType::kBootComplete);
    assert(records[2].sequence == 3);
    assert(records[2].boot_session_id == "12345678-1234-1234-1234-123456789abc");
    assert(records[2].timestamp_unix_ms == 1700000000000ULL);
    assert(!agent.StartBootAttempt());

    for (const auto& record : records)
        assert(unlink((std::string(directory) + "/" + record.record_id + ".azdr").c_str()) == 0);
    assert(unlink((std::string(directory) + "/.adamz-rom-spool.lock").c_str()) == 0);
    assert(rmdir(directory) == 0);
    return 0;
}
