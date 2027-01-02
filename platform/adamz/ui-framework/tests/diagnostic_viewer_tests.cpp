#include "adamz/ui/diagnostic_viewer.h"
#include "adamz/diagnostics/posix_rom_diagnostic_archive_reader.h"
#include "adamz/diagnostics/posix_rom_diagnostic_archive_sink.h"

#include <cassert>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace adamz::diagnostics;
using namespace adamz::ui;

int main() {
    char path[] = "/tmp/adamz-diagnostic-viewer-XXXXXX";
    char* directory = mkdtemp(path);
    assert(directory != nullptr);
    assert(chmod(directory, 0700) == 0);
    {
        PosixBootDiagnosticsStore store(directory);
        assert(store.Initialize());
        BootDiagnosticEvent event;
        event.sequence = 1;
        event.timestamp_unix_seconds = 1700000000;
        event.boot_session_id = "boot-viewer";
        event.severity = DiagnosticSeverity::kCritical;
        event.source = DiagnosticSource::kPstore;
        event.code = "PREVIOUS_BOOT_PANIC";
        event.summary = "Previous boot failure preserved";
        assert(store.Append(event));

        PosixRomDiagnosticArchiveSink sink(directory);
        RomDiagnosticRecord rom;
        rom.type = RomDiagnosticRecordType::kBootFailure;
        rom.record_id = "viewer-rom-failure";
        rom.timestamp_unix_ms = 1700000000123ULL;
        rom.monotonic_elapsed_ms = 5000;
        rom.rom_install_id = "viewer-install";
        rom.rom_fingerprint = "test-build";
        rom.boot_session_id = "viewer-rom-session";
        rom.sequence = 1;
        rom.source = "init";
        rom.payload = {'p','a','s','s','w','o','r','d','=','s','e','c','r','e','t'};
        assert(sink.Commit(rom));
        PosixRomDiagnosticArchiveReader rom_reader(directory);
        DiagnosticLogService service(store, &rom_reader);
        DiagnosticViewerPresenter presenter(service);
        DiagnosticViewerModel model;
        DiagnosticLogQuery query;
        assert(presenter.Refresh(query, 50, &model));
        assert(model.rows.size() == 1);
        assert(model.rows[0].severity == "Critical");
        assert(model.rows[0].source == "Pstore");
        assert(!model.has_selection);
        assert(!presenter.Select(1, &model));
        assert(presenter.Select(0, &model));
        assert(model.has_selection);
        assert(model.detail.find("PREVIOUS_BOOT_PANIC") != std::string::npos);
        assert(model.detail.find("boot-viewer") != std::string::npos);

        DiagnosticExportOptions options;
        std::string output = "stale";
        assert(!presenter.Export(query, 50, options, false, &output));
        assert(output.empty());
        assert(presenter.Export(query, 50, options, true, &output));
        assert(output.find("PREVIOUS_BOOT_PANIC") != std::string::npos);
        RomDiagnosticViewerModel rom_model;
        RomDiagnosticArchiveQuery rom_query;
        rom_query.boot_session_id = "viewer-rom-session";
        assert(presenter.RefreshRomRecords(rom_query, &rom_model));
        assert(rom_model.rows.size() == 1);
        assert(rom_model.rows[0].type == "Boot failure");
        assert(rom_model.rows[0].payload_bytes == 15);
        assert(presenter.SelectRomRecord(0, &rom_model));
        assert(rom_model.detail.find("viewer-rom-session") != std::string::npos);
        assert(rom_model.detail.find("secret") == std::string::npos);
        assert(!presenter.SelectRomRecord(1, &rom_model));

        output = "stale";
        assert(!presenter.ExportRomMetadata(rom_query, options, false, &output));
        assert(output.empty());
        assert(presenter.ExportRomMetadata(rom_query, options, true, &output));
        assert(output.find("viewer-rom-failure") != std::string::npos);
        assert(output.find("viewer-rom-session") != std::string::npos);
        assert(output.find("\"payload_included\":false") != std::string::npos);
        assert(output.find("secret") == std::string::npos);
        assert(output.find("test-build") == std::string::npos);
        assert(output.find("viewer-install") == std::string::npos);

        options.max_bytes = 8;
        assert(presenter.ExportRomMetadata(rom_query, options, true, &output));
        assert(output == "[]");
        options.max_bytes = 1;
        assert(!presenter.ExportRomMetadata(rom_query, options, true, &output));
        assert(output.empty());
        assert(!presenter.Refresh(query, 0, &model));
        assert(model.rows.empty());
        assert(!presenter.Select(0, &model));

        // Recovery event viewing must redact sensitive values just like export.
        BootDiagnosticEvent sensitive;
        sensitive.sequence = 2;
        sensitive.timestamp_unix_seconds = 1700000001;
        sensitive.boot_session_id = "boot-sensitive";
        sensitive.severity = DiagnosticSeverity::kWarning;
        sensitive.source = DiagnosticSource::kInit;
        sensitive.code = "INIT_CREDENTIAL";
        sensitive.summary = "token=abc123 password=hunter2 authorization=Bearer xyz789";
        assert(store.Append(sensitive));
        DiagnosticLogQuery sensitive_query;
        sensitive_query.boot_session_id = "boot-sensitive";
        assert(presenter.Refresh(sensitive_query, 50, &model));
        assert(model.rows.size() == 1);
        assert(model.rows[0].summary.find("abc123") == std::string::npos);
        assert(model.rows[0].summary.find("hunter2") == std::string::npos);
        assert(presenter.Select(0, &model));
        assert(model.detail.find("[REDACTED]") != std::string::npos);
        assert(model.detail.find("abc123") == std::string::npos);
        assert(model.detail.find("hunter2") == std::string::npos);
        assert(model.detail.find("xyz789") == std::string::npos);
    }
    const std::string active = std::string(directory) + "/boot-diagnostics.bin";
    const std::string lock = std::string(directory) + "/boot-diagnostics.lock";
    const std::string rotated = std::string(directory) + "/boot-diagnostics.1.bin";
    (void)unlink(active.c_str());
    (void)unlink(lock.c_str());
    (void)unlink(rotated.c_str());
    (void)unlink((std::string(directory) + "/viewer-rom-failure.azdr").c_str());
    assert(rmdir(directory) == 0);
    return 0;
}
