#include "adamz/diagnostics/recovery_diagnostics_startup.h"
#include "adamz/diagnostics/posix_rom_diagnostic_archive_sink.h"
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
    std::uint64_t NowUnixSeconds() const override { return 1700001234; }
};

void WriteFile(const std::string& path, const std::string& contents) {
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    assert(write(fd, contents.data(), contents.size()) ==
           static_cast<ssize_t>(contents.size()));
    assert(close(fd) == 0);
}
}  // namespace

int main() {
    using namespace adamz::diagnostics;

    char archive_template[] = "/tmp/adamz-diagnostics-archive-XXXXXX";
    char pstore_template[] = "/tmp/adamz-diagnostics-pstore-XXXXXX";
    char rom_template[] = "/tmp/adamz-diagnostics-rom-XXXXXX";
    char* archive = mkdtemp(archive_template);
    char* pstore = mkdtemp(pstore_template);
    char* rom_spool_directory = mkdtemp(rom_template);
    assert(archive != nullptr && pstore != nullptr &&
           rom_spool_directory != nullptr);
    assert(chmod(archive, 0700) == 0);
    assert(chmod(pstore, 0700) == 0);
    assert(chmod(rom_spool_directory, 0700) == 0);
    WriteFile(std::string(pstore) + "/dmesg-ramoops-0", "panic log");

    // Prepare one complete ROM-side record before recovery starts. The
    // importer must durably archive it before pstore consumes archive space.
    PosixRomDiagnosticSpool rom_spool(rom_spool_directory);
    assert(rom_spool.Initialize());
    RomDiagnosticRecord rom_record;
    rom_record.type = RomDiagnosticRecordType::kBootFailure;
    rom_record.record_id = "rom-session-1";
    rom_record.timestamp_unix_ms = 1700000000000ULL;
    rom_record.monotonic_elapsed_ms = 0;
    rom_record.rom_install_id = "trusted-install-test";
    rom_record.rom_fingerprint = "test/device:15/BUILD/userdebug";
    rom_record.boot_session_id = "rom-session";
    rom_record.sequence = 1;
    rom_record.source = "agent";
    const std::string failure = "previous boot incomplete; cause unknown";
    rom_record.payload.assign(failure.begin(), failure.end());
    assert(rom_spool.Append(rom_record));

    PosixBootDiagnosticsStore store(archive);
    Clock clock;
    BootDiagnosticsRecorder recorder(store, clock);
    PosixPstoreCollector collector(pstore, archive);
    PosixRomDiagnosticArchiveSink archive_sink(archive);
    PosixRomDiagnosticImporter importer(rom_spool_directory, geteuid(),
                                        archive_sink);
    RecoveryDiagnosticsStartup startup(
        store, recorder, collector, "test-boot-session");
    startup.SetRomImporter(&importer);

    const auto report = startup.Start(1700001234);
    assert(report.store_ready);
    assert(report.session_started);
    assert(report.startup_event_recorded);
    assert(report.rom_import_attempted);
    assert(report.rom_import_succeeded);
    assert(report.rom_records_imported == 1);
    assert(report.rom_records_remaining == 0);
    assert(report.pstore.source_available);
    assert(report.pstore.destination_available);
    assert(report.pstore.files_preserved == 1);
    assert(recorder.active());
    assert(access((std::string(archive) +
        "/rom-session-1.azdr").c_str(), F_OK) == 0);
    assert(access((std::string(rom_spool_directory) +
        "/rom-session-1.azdr").c_str(), F_OK) != 0);
    assert(access((std::string(archive) +
        "/pstore-1700001234-dmesg-ramoops-0.log").c_str(), F_OK) == 0);
    assert(access((std::string(pstore) + "/dmesg-ramoops-0").c_str(), F_OK) == 0);

    // A second recovery startup with no ROM source records must remain safe;
    // the committed archive record is not duplicated or re-imported.
    RomDiagnosticImportResult retry_result;
    assert(importer.ImportAvailable(&retry_result));
    assert(retry_result.imported == 0);
    assert(retry_result.remaining == 0);

    unlink((std::string(archive) +
        "/pstore-1700001234-dmesg-ramoops-0.log").c_str());
    unlink((std::string(archive) + "/rom-session-1.azdr").c_str());
    unlink((std::string(archive) + "/boot-diagnostics.bin").c_str());
    unlink((std::string(archive) + "/boot-diagnostics.lock").c_str());
    unlink((std::string(pstore) + "/dmesg-ramoops-0").c_str());
    unlink((std::string(rom_spool_directory) +
        "/.adamz-rom-spool.lock").c_str());
    assert(rmdir(pstore) == 0);
    assert(rmdir(rom_spool_directory) == 0);
    assert(rmdir(archive) == 0);
    return 0;
}
