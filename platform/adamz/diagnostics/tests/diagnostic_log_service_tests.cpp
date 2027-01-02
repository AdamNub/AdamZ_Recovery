#include "adamz/diagnostics/diagnostic_log_service.h"

#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::diagnostics;

int main() {
    char path[] = "/tmp/adamz-log-service-XXXXXX";
    char* directory = mkdtemp(path);
    assert(directory != nullptr);
    assert(chmod(directory, 0700) == 0);

    {
        PosixBootDiagnosticsStore store(directory);
        assert(store.Initialize());
        BootDiagnosticEvent first;
        first.sequence = 1;
        first.timestamp_unix_seconds = 1700000000;
        first.boot_session_id = "boot-old";
        first.severity = DiagnosticSeverity::kInfo;
        first.source = DiagnosticSource::kRecoveryStartup;
        first.code = "RECOVERY_START";
        first.summary = "Recovery startup completed";
        assert(store.Append(first));

        BootDiagnosticEvent second = first;
        second.sequence = 2;
        second.timestamp_unix_seconds++;
        second.severity = DiagnosticSeverity::kError;
        second.source = DiagnosticSource::kKernel;
        second.code = "KERNEL_PANIC";
        second.summary = "Previous kernel panic captured";
        assert(store.Append(second));

        DiagnosticLogService service(store);
        DiagnosticLogQuery query;
        query.filter_severity = true;
        query.severity = DiagnosticSeverity::kError;
        std::vector<BootDiagnosticEvent> events;
        assert(service.QueryRecent(query, 100, &events));
        assert(events.size() == 1 && events.front().sequence == 2);

        DiagnosticExportOptions options;
        std::string json = "stale";
        assert(service.ExportRecentJson(query, 100, options, &json));
        assert(json.find("KERNEL_PANIC") != std::string::npos);
        assert(json.find("RECOVERY_START") == std::string::npos);

        assert(!service.QueryRecent(query, 0, &events));
        assert(events.empty());
        assert(!service.QueryRecent(query, 10, nullptr));
        assert(!service.ExportRecentJson(query, 0, options, &json));
        assert(json.empty());
        assert(!service.ExportRecentJson(query, 10, options, nullptr));

        // Filters must reach records older than the newest 1000 events.
        for (std::uint64_t i = 3; i <= 1002; ++i) {
            BootDiagnosticEvent event;
            event.sequence = i;
            event.timestamp_unix_seconds = 1700000000 + i;
            event.boot_session_id = "boot-old";
            event.severity = DiagnosticSeverity::kInfo;
            event.source = DiagnosticSource::kRecoveryStartup;
            event.code = "TRAILING_EVENT";
            event.summary = "Routine startup event";
            assert(store.Append(event));
        }
        DiagnosticLogQuery historic;
        historic.text = "KERNEL_PANIC";
        std::vector<BootDiagnosticEvent> found;
        assert(service.QueryRecent(historic, 100, &found));
        assert(found.size() == 1 && found.front().sequence == 2);
        historic.text = "RECOVERY_START";
        assert(service.QueryRecent(historic, 100, &found));
        assert(found.size() == 1 && found.front().sequence == 1);
        DiagnosticLogQuery capped;
        capped.limit = 10;
        assert(service.QueryRecent(capped, 2, &found));
        assert(found.size() == 2 && found.front().sequence == 1 &&
               found.back().sequence == 2);

        // Controlled export publication to a private caller-chosen destination.
        char export_template[] = "/tmp/adamz-log-export-XXXXXX";
        char* export_directory = mkdtemp(export_template);
        assert(export_directory != nullptr && chmod(export_directory, 0700) == 0);
        PosixDiagnosticExportWriter writer(export_directory);
        DiagnosticExportOptions export_options;
        DiagnosticLogQuery export_query;
        export_query.text = "KERNEL_PANIC";
        const std::string export_path = std::string(export_directory) + "/diagnostics.json";
        assert(!service.ExportRecentJsonTo(export_query, 100, export_options, false,
                                           writer, "diagnostics.json"));
        assert(access(export_path.c_str(), F_OK) != 0);
        assert(service.ExportRecentJsonTo(export_query, 100, export_options, true,
                                          writer, "diagnostics.json"));
        std::string published;
        {
            const int fd = open(export_path.c_str(), O_RDONLY | O_CLOEXEC);
            assert(fd >= 0);
            struct stat st{};
            assert(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                   st.st_uid == geteuid() && (st.st_mode & 0077) == 0);
            published.resize(static_cast<std::size_t>(st.st_size));
            assert(read(fd, published.data(), published.size()) ==
                   static_cast<ssize_t>(published.size()));
            close(fd);
        }
        assert(published.find("KERNEL_PANIC") != std::string::npos);
        // Byte-identical retry is idempotent; different content never overwrites.
        assert(writer.WriteJson("diagnostics.json", published, true));
        assert(!writer.WriteJson("diagnostics.json", "[]", true));
        assert(!writer.WriteJson("../escape.json", "[]", true));
        assert(unlink(export_path.c_str()) == 0);
        assert(unlink((std::string(export_directory) + "/.adamz-export.lock").c_str()) == 0);
        assert(rmdir(export_directory) == 0);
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
