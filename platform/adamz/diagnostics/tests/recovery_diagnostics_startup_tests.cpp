#include "adamz/diagnostics/recovery_diagnostics_startup.h"

#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
class Clock final : public adamz::diagnostics::IBootDiagnosticsClock {
public:
    std::uint64_t NowUnixSeconds() const override { return 1700001234; }
};
void WriteFile(const std::string& path, const std::string& contents) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    assert(write(fd, contents.data(), contents.size()) ==
           static_cast<ssize_t>(contents.size()));
    assert(close(fd) == 0);
}
}

int main() {
    char archive_template[] = "/tmp/adamz-diagnostics-archive-XXXXXX";
    char pstore_template[] = "/tmp/adamz-diagnostics-pstore-XXXXXX";
    char* archive = mkdtemp(archive_template);
    char* pstore = mkdtemp(pstore_template);
    assert(archive != nullptr && pstore != nullptr);
    assert(chmod(archive, 0700) == 0);
    assert(chmod(pstore, 0700) == 0);
    WriteFile(std::string(pstore) + "/dmesg-ramoops-0", "panic log");

    adamz::diagnostics::PosixBootDiagnosticsStore store(archive);
    Clock clock;
    adamz::diagnostics::BootDiagnosticsRecorder recorder(store, clock);
    adamz::diagnostics::PosixPstoreCollector collector(pstore, archive);
    adamz::diagnostics::RecoveryDiagnosticsStartup startup(
        store, recorder, collector, "test-boot-session");

    const auto report = startup.Start(1700001234);
    assert(report.store_ready);
    assert(report.session_started);
    assert(report.startup_event_recorded);
    assert(report.pstore.source_available);
    assert(report.pstore.destination_available);
    assert(report.pstore.files_preserved == 1);
    assert(recorder.active());
    assert(access((std::string(archive) +
        "/pstore-1700001234-dmesg-ramoops-0.log").c_str(), F_OK) == 0);
    assert(access((std::string(pstore) + "/dmesg-ramoops-0").c_str(), F_OK) == 0);

    unlink((std::string(archive) +
        "/pstore-1700001234-dmesg-ramoops-0.log").c_str());
    unlink((std::string(pstore) + "/dmesg-ramoops-0").c_str());
    unlink((std::string(archive) + "/boot-diagnostics.bin").c_str());
    unlink((std::string(archive) + "/boot-diagnostics.lock").c_str());
    assert(rmdir(pstore) == 0);
    assert(rmdir(archive) == 0);
    return 0;
}
