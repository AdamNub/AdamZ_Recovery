#include "adamz/diagnostics/recovery_diagnostics_runtime.h"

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
    char* archive = mkdtemp(archive_template);
    char* pstore = mkdtemp(pstore_template);
    assert(archive != nullptr && pstore != nullptr);
    assert(chmod(archive, 0700) == 0);
    assert(chmod(pstore, 0700) == 0);
    WriteFile(std::string(pstore) + "/console-ramoops-0");
    Clock clock;

    {
        adamz::diagnostics::RecoveryDiagnosticsRuntime runtime(
            archive, pstore, clock, "runtime-test-session");
        assert(!runtime.started());
        assert(runtime.RegisterTwrpStartupHook());
        assert(runtime.RegisterTwrpStartupHook());
        assert(adamz_diagnostics_notify_recovery_startup() ==
               ADAMZ_DIAGNOSTICS_LIFECYCLE_READY);
        assert(runtime.started());
        assert(runtime.report().startup_event_recorded);
        assert(runtime.report().pstore.files_preserved == 1);
        assert(adamz_diagnostics_notify_recovery_startup() ==
               ADAMZ_DIAGNOSTICS_LIFECYCLE_NOT_HANDLED);
    }

    unlink((std::string(archive) +
        "/pstore-1700004567-console-ramoops-0.log").c_str());
    unlink((std::string(pstore) + "/console-ramoops-0").c_str());
    unlink((std::string(archive) + "/boot-diagnostics.bin").c_str());
    unlink((std::string(archive) + "/boot-diagnostics.lock").c_str());
    assert(rmdir(pstore) == 0);
    assert(rmdir(archive) == 0);
    return 0;
}
