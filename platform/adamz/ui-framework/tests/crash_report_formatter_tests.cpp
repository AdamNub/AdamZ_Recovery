#include "adamz/ui/crash_report_formatter.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace adamz::ui;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

std::string MakeTempDir() {
    const char* tmpdir = std::getenv("TMPDIR");
    std::string base = tmpdir && *tmpdir ? tmpdir : "/tmp";
    std::string tmpl = base + "/adamz-crash-report-XXXXXX";
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    char* created = mkdtemp(buf.data());
    Check(created != nullptr, "mkdtemp succeeded");
    return std::string(created);
}

}  // namespace

int main() {
    DiagnosticViewerModel viewer;
    viewer.rows = {
        {0, 1, 100, "boot-1", "INFO", "recovery", "START", "Recovery booted"},
        {1, 2, 101, "boot-1", "warning", "pstore", "PARTIAL", "Missing dmesg"},
        {2, 3, 102, "boot-1", "ERROR", "storage", "MOUNT_FAIL", "Mount denied"},
    };
    HardwareInfoView hw;
    hw.headline = "Test Device";
    hw.identity_verified = true;

    auto report = BuildCrashReportSummary(viewer, &hw);
    Check(report.ok(), "crash report built");
    Check(report.value().total_events == 3, "total count");
    Check(report.value().error_count == 1 && report.value().warning_count == 1 &&
              report.value().info_count == 1,
          "severity counts accurate");
    Check(report.value().formatted_text.find("Device: Test Device (verified)") != std::string::npos,
          "hardware header included");
    Check(report.value().formatted_text.find("MOUNT_FAIL") != std::string::npos,
          "event details included");

    DiagnosticViewerModel sensitive_viewer;
    sensitive_viewer.rows = {
        {0, 4, 103, "boot-2", "ERROR", "service", "AUTH",
         "user=alice@example.com ip=192.168.1.22 Authorization: Bearer topsecret"},
    };
    auto redacted_report = BuildCrashReportSummary(sensitive_viewer, nullptr);
    Check(redacted_report.ok(), "sensitive report built");
    Check(redacted_report.value().formatted_text.find("alice@example.com") == std::string::npos &&
              redacted_report.value().formatted_text.find("192.168.1.22") == std::string::npos &&
              redacted_report.value().formatted_text.find("topsecret") == std::string::npos,
          "report summary redacts email, IP and bearer credentials");

    // Truncation test.
    auto trunc = BuildCrashReportSummary(viewer, &hw, 200);
    Check(trunc.ok() && trunc.value().formatted_text.size() <= 200,
          "bounded report stays within byte limit");

    const std::string dir = MakeTempDir();
    const std::string out_path = dir + "/report.txt";
    const std::string sym_path = dir + "/report_sym.txt";
    const std::string sensitive_path = dir + "/sensitive.txt";

    Check(!ExportCrashReportFile(out_path, report.value().formatted_text, false).ok(),
          "unconfirmed export refused");
    Check(ExportCrashReportFile(out_path, report.value().formatted_text, true).ok(),
          "confirmed export succeeded");

    struct stat st {};
    Check(stat(out_path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600,
          "exported report mode is 0600");

    Check(symlink(out_path.c_str(), sym_path.c_str()) == 0, "symlink created");
    Check(!ExportCrashReportFile(sym_path, report.value().formatted_text, true).ok(),
          "symlink destination refused");
    Check(!ExportCrashReportFile(out_path, report.value().formatted_text, true).ok(),
          "existing destination is never replaced");
    const std::string sensitive_raw =
        "user=alice@example.com ip=192.168.1.22 Authorization: Bearer topsecret";
    Check(ExportCrashReportFile(sensitive_path, sensitive_raw, true).ok(),
          "direct export redacts untrusted report content");
    std::ifstream sensitive_file(sensitive_path, std::ios::binary);
    const std::string sensitive_saved((std::istreambuf_iterator<char>(sensitive_file)),
                                      std::istreambuf_iterator<char>());
    Check(sensitive_saved.find("alice@example.com") == std::string::npos &&
              sensitive_saved.find("192.168.1.22") == std::string::npos &&
              sensitive_saved.find("topsecret") == std::string::npos,
          "exported file contains no raw email, IP or bearer credential");

    unlink(sym_path.c_str());
    unlink(out_path.c_str());
    unlink(sensitive_path.c_str());
    rmdir(dir.c_str());

    std::cout << "All crash report formatter tests passed\n";
    return 0;
}
