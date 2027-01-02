#include "adamz/diagnostics/recovery_diagnostics_runtime.h"
#include "adamz/diagnostics/posix_rom_diagnostic_spool.h"
#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
namespace {
class Clock final : public adamz::diagnostics::IBootDiagnosticsClock {
public:
    std::uint64_t NowUnixSeconds() const override { return 1700004567; }
};
void WriteFile(const std::string& path) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    const char value[] = "previous boot failure";
    assert(write(fd, value, sizeof(value) - 1) == static_cast<ssize_t>(sizeof(value) - 1));
    assert(close(fd) == 0);
}
}
int main() {
    char archive_template[] = "/tmp/adamz-diagnostics-runtime-XXXXXX";
    char pstore_template[] = "/tmp/adamz-diagnostics-runtime-pstore-XXXXXX";
    char spool_template[] = "/tmp/adamz-diagnostics-runtime-spool-XXXXXX";
    char* archive = mkdtemp(archive_template);
    char* pstore = mkdtemp(pstore_template);
    char* spool_path = mkdtemp(spool_template);
    assert(archive && pstore && spool_path);
    assert(chmod(archive, 0700) == 0 && chmod(pstore, 0700) == 0 &&
           chmod(spool_path, 0700) == 0);
    WriteFile(std::string(pstore) + "/console-ramoops-0");
    adamz::diagnostics::PosixRomDiagnosticSpool spool(spool_path);
    assert(spool.Initialize());
    adamz::diagnostics::RomDiagnosticRecord record;
    record.type = adamz::diagnostics::RomDiagnosticRecordType::kBootFailure;
    record.record_id = "rom-failure-1";
    record.timestamp_unix_ms = 1700004000000ULL;
    record.monotonic_elapsed_ms = 12000;
    record.rom_install_id = "install-1";
    record.rom_fingerprint = "fingerprint-1";
    record.boot_session_id = "rom-session-1";
    record.sequence = 1;
    record.source = "init";
    record.payload = {'b','o','o','t',' ','f','a','i','l'};
    assert(spool.Append(record));
    Clock clock;
    {
        adamz::diagnostics::RecoveryDiagnosticsRuntime runtime(
            archive, pstore, clock, "runtime-test-session", spool_path, geteuid());
        assert(!runtime.started());
        assert(runtime.RegisterTwrpStartupHook());
        assert(runtime.RegisterTwrpStartupHook());
        assert(adamz_diagnostics_notify_recovery_startup() ==
               ADAMZ_DIAGNOSTICS_LIFECYCLE_READY);
        assert(runtime.started());
        assert(runtime.report().startup_event_recorded);
        assert(runtime.report().pstore.files_preserved == 1);
        assert(runtime.report().rom_import_attempted);
        assert(runtime.report().rom_import_succeeded);
        assert(runtime.report().rom_records_imported == 1);
        assert(runtime.report().rom_records_remaining == 0);
        assert(access((std::string(archive) + "/rom-failure-1.azdr").c_str(), F_OK) == 0);
        assert(access((std::string(spool_path) + "/rom-failure-1.azdr").c_str(), F_OK) != 0);
        assert(adamz_diagnostics_notify_recovery_startup() ==
               ADAMZ_DIAGNOSTICS_LIFECYCLE_NOT_HANDLED);
    }
    unlink((std::string(archive) + "/pstore-1700004567-console-ramoops-0.log").c_str());
    unlink((std::string(archive) + "/rom-failure-1.azdr").c_str());
    unlink((std::string(pstore) + "/console-ramoops-0").c_str());
    unlink((std::string(archive) + "/boot-diagnostics.bin").c_str());
    unlink((std::string(archive) + "/boot-diagnostics.lock").c_str());
    unlink((std::string(spool_path) + "/.adamz-rom-spool.lock").c_str());
    assert(rmdir(spool_path) == 0 && rmdir(pstore) == 0 && rmdir(archive) == 0);
    return 0;
}
