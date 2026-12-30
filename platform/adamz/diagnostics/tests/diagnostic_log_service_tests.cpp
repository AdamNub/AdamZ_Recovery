#include "adamz/diagnostics/diagnostic_log_service.h"

#include <cassert>
#include <cstdlib>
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
