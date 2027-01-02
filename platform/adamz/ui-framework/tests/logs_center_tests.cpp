#include "adamz/ui/logs_center.h"

#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::diagnostics;
using namespace adamz::ui;

namespace {
BootDiagnosticEvent Event(std::uint64_t sequence, DiagnosticSeverity severity,
                          const char* session, const char* code,
                          const char* summary) {
    BootDiagnosticEvent event;
    event.sequence = sequence;
    event.timestamp_unix_seconds = 1700000000 + sequence;
    event.boot_session_id = session;
    event.severity = severity;
    event.source = DiagnosticSource::kRecoveryStartup;
    event.code = code;
    event.summary = summary;
    return event;
}
}  // namespace

int main() {
    char path[] = "/tmp/adamz-logs-center-XXXXXX";
    char* directory = mkdtemp(path);
    assert(directory != nullptr && chmod(directory, 0700) == 0);
    {
        PosixBootDiagnosticsStore store(directory);
        assert(store.Initialize());
        assert(store.Append(Event(1, DiagnosticSeverity::kInfo, "boot-a",
                                  "START", "Recovery startup completed")));
        assert(store.Append(Event(2, DiagnosticSeverity::kError, "boot-a",
                                  "PANIC", "password=secret previous boot panic")));
        assert(store.Append(Event(3, DiagnosticSeverity::kCritical, "boot-b",
                                  "WATCHDOG", "Watchdog reset detected")));

        char export_dir[] = "/tmp/adamz-logs-center-export-XXXXXX";
        char* destination = mkdtemp(export_dir);
        assert(destination != nullptr && chmod(destination, 0700) == 0);
        PosixDiagnosticExportWriter writer(destination);
        PosixRomDiagnosticArchiveReader rom_reader(directory);
        DiagnosticLogService service(store, &rom_reader);
        LogsCenterPresenter center(service);
        DiagnosticViewerModel events;
        RomDiagnosticViewerModel roms;

        LogsCenterOptions all;
        assert(center.Refresh(all, &events, &roms));
        assert(events.rows.size() == 3 && roms.rows.empty());
        assert(center.SelectEvent(1, &events));
        assert(events.detail.find("[REDACTED]") != std::string::npos);
        assert(events.detail.find("secret") == std::string::npos);

        LogsCenterOptions errors;
        errors.filter = LogsCenterFilter::kErrorsAndCritical;
        assert(center.Refresh(errors, &events, &roms));
        assert(events.rows.size() == 2);
        assert(events.rows[0].code == "PANIC" && events.rows[1].code == "WATCHDOG");

        LogsCenterOptions session;
        session.filter = LogsCenterFilter::kBootSessions;
        session.search_text = "boot-b";
        assert(center.Refresh(session, &events, &roms));
        assert(events.rows.size() == 1 && events.rows[0].session_id == "boot-b");

        LogsCenterOptions search;
        search.filter = LogsCenterFilter::kTextSearch;
        search.search_text = "WATCHDOG";
        assert(center.Refresh(search, &events, &roms));
        assert(events.rows.size() == 1 && events.rows[0].code == "WATCHDOG");

        DiagnosticExportOptions export_options;
        std::string json = "stale";
        assert(!center.Export(errors, export_options, false, writer,
                              "errors.json", &json));
        assert(json.empty());
        assert(center.Export(errors, export_options, true, writer,
                             "errors.json", &json));
        assert(json.find("PANIC") != std::string::npos);
        assert(json.find("secret") == std::string::npos);
        struct stat st{};
        const std::string exported = std::string(destination) + "/errors.json";
        assert(stat(exported.c_str(), &st) == 0 && st.st_size > 0 &&
               (st.st_mode & 0077) == 0);

        assert(!center.Refresh(errors, nullptr));
        assert(unlink(exported.c_str()) == 0);
        assert(unlink((std::string(destination) + "/.adamz-export.lock").c_str()) == 0);
        assert(rmdir(destination) == 0);
    }
    assert(unlink((std::string(directory) + "/boot-diagnostics.bin").c_str()) == 0);
    assert(unlink((std::string(directory) + "/boot-diagnostics.lock").c_str()) == 0);
    assert(rmdir(directory) == 0);
    return 0;
}
