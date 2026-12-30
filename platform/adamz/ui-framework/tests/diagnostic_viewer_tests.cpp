#include "adamz/ui/diagnostic_viewer.h"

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

        DiagnosticLogService service(store);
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
        assert(!presenter.Refresh(query, 0, &model));
        assert(model.rows.empty());
        assert(!presenter.Select(0, &model));
    }
    const std::string active = std::string(directory) + "/boot-diagnostics.bin";
    const std::string lock = std::string(directory) + "/boot-diagnostics.lock";
    const std::string rotated = std::string(directory) + "/boot-diagnostics.1.bin";
    (void)unlink(active.c_str());
    (void)unlink(lock.c_str());
    (void)unlink(rotated.c_str());
    assert(rmdir(directory) == 0);
    return 0;
}
