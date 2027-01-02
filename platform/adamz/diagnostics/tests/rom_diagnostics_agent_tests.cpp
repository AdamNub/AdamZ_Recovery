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
    explicit Identity(std::string session = "12345678-1234-1234-1234-123456789abc") : session_(std::move(session)) {}
    bool ReadIdentity(adamz::diagnostics::RomDiagnosticsIdentity* out) const override {
        if (out == nullptr) return false;
        out->rom_install_id = "install-test";
        out->rom_fingerprint = "test/device:15/BUILD/userdebug";
        out->boot_session_id = session_;
        return true;
    }
private:
    std::string session_;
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
    RomDiagnosticsAgent restarted_agent(spool, identity, clock);
    assert(restarted_agent.StartBootAttempt());
    assert(restarted_agent.active());
    std::vector<RomDiagnosticRecord> resumed_records;
    assert(spool.ReadAll(&resumed_records));
    assert(resumed_records.size() == 1);
    assert(agent.RecordCapture(RomDiagnosticRecordType::kLogSnapshot,
                               "logcat-main", {'l', 'o', 'g'}));
    assert(agent.next_sequence() == 3);
    assert(agent.RecordBootComplete());
    assert(!agent.active());
    assert(agent.RecordCapture(RomDiagnosticRecordType::kTombstone,
                               "tombstone", {'x'}));
    RomDiagnosticsAgent post_boot_restart(spool, identity, clock);
    assert(post_boot_restart.StartBootAttempt());
    assert(!post_boot_restart.active());
    assert(post_boot_restart.RecordCapture(RomDiagnosticRecordType::kServiceFailure,
                                           "init", {'f'}));

    std::vector<RomDiagnosticRecord> records;
    assert(spool.ReadAll(&records));
    assert(records.size() == 5);
    assert(records[0].type == RomDiagnosticRecordType::kBootStart);
    assert(records[1].type == RomDiagnosticRecordType::kLogSnapshot);
    assert(records[2].type == RomDiagnosticRecordType::kBootComplete);
    assert(records[2].sequence == 3);
    assert(records[3].type == RomDiagnosticRecordType::kTombstone);
    assert(records[4].type == RomDiagnosticRecordType::kServiceFailure);
    assert(records[4].sequence == 5);
    assert(records[2].boot_session_id == "12345678-1234-1234-1234-123456789abc");
    assert(records[2].timestamp_unix_ms == 1700000000000ULL);
    assert(!agent.StartBootAttempt());

    char failed_path[] = "/tmp/adamz-rom-agent-failed-XXXXXX";
    char* failed_directory = mkdtemp(failed_path);
    assert(failed_directory != nullptr);
    assert(chmod(failed_directory, 0700) == 0);
    {
        PosixRomDiagnosticSpool failed_spool(failed_directory);
        RomDiagnosticsAgent failed_agent(failed_spool, identity, clock);
        assert(failed_agent.StartBootAttempt());
        assert(failed_agent.RecordBootFailure({'b', 'a', 'd'}));
        assert(!failed_agent.RecordCapture(RomDiagnosticRecordType::kLogSnapshot,
                                           "logcat", {'x'}));
        std::vector<RomDiagnosticRecord> failed_records;
        assert(failed_spool.ReadAll(&failed_records));
        assert(failed_records.size() == 2);
        for (const auto& record : failed_records)
            assert(unlink((std::string(failed_directory) + "/" + record.record_id + ".azdr").c_str()) == 0);
        assert(unlink((std::string(failed_directory) + "/.adamz-rom-spool.lock").c_str()) == 0);
    }
    assert(rmdir(failed_directory) == 0);

    for (const auto& record : records)
        assert(unlink((std::string(directory) + "/" + record.record_id + ".azdr").c_str()) == 0);
    assert(unlink((std::string(directory) + "/.adamz-rom-spool.lock").c_str()) == 0);
    assert(rmdir(directory) == 0);

    char interrupted_path[] = "/tmp/adamz-rom-agent-interrupted-XXXXXX";
    char* interrupted_directory = mkdtemp(interrupted_path);
    assert(interrupted_directory != nullptr);
    assert(chmod(interrupted_directory, 0700) == 0);
    {
        PosixRomDiagnosticSpool interrupted_spool(interrupted_directory);
        assert(interrupted_spool.Initialize());
        RomDiagnosticRecord unfinished;
        unfinished.type = RomDiagnosticRecordType::kBootStart;
        unfinished.record_id = "oldsession-1";
        unfinished.timestamp_unix_ms = 1699999990000ULL;
        unfinished.monotonic_elapsed_ms = 100;
        unfinished.rom_install_id = "install-test";
        unfinished.rom_fingerprint = "test/device:15/BUILD/userdebug";
        unfinished.boot_session_id = "oldsession";
        unfinished.sequence = 1;
        unfinished.source = "init";
        assert(interrupted_spool.Append(unfinished));

        Identity next_identity("nextsession");
        RomDiagnosticsAgent next_agent(interrupted_spool, next_identity, clock);
        assert(next_agent.StartBootAttempt());
        std::vector<RomDiagnosticRecord> recovered;
        assert(interrupted_spool.ReadAll(&recovered));
        bool saw_previous_failure = false;
        bool saw_new_start = false;
        for (const auto& item : recovered) {
            if (item.boot_session_id == "oldsession" &&
                item.type == RomDiagnosticRecordType::kBootFailure) {
                saw_previous_failure = true;
                const std::string payload(item.payload.begin(), item.payload.end());
                assert(payload.find("cause unknown") != std::string::npos);
                assert(item.monotonic_elapsed_ms == 0);
            }
            if (item.boot_session_id == "nextsession" &&
                item.type == RomDiagnosticRecordType::kBootStart)
                saw_new_start = true;
        }
        assert(saw_previous_failure && saw_new_start);
        for (const auto& item : recovered)
            assert(unlink((std::string(interrupted_directory) + "/" + item.record_id + ".azdr").c_str()) == 0);
        assert(unlink((std::string(interrupted_directory) + "/.adamz-rom-spool.lock").c_str()) == 0);
    }
    assert(rmdir(interrupted_directory) == 0);
    return 0;
}
