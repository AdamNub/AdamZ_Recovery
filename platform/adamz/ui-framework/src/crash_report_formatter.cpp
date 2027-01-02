#include "adamz/ui/crash_report_formatter.h"
#include "adamz/diagnostics/diagnostic_log_export.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace adamz::ui {
namespace {

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "crash-report-formatter", false, false};
}

std::string ToLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

std::string ParentDirectory(const std::string& path) {
    const auto slash = path.find_last_of('/');
    if (slash == std::string::npos) return ".";
    if (slash == 0) return "/";
    return path.substr(0, slash);
}

bool WriteAll(int fd, const char* data, std::size_t size) {
    while (size > 0) {
        const ssize_t n = write(fd, data, size);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        data += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}

bool IsUnsafeDestination(const std::string& path) {
    struct stat st {};
    if (lstat(path.c_str(), &st) == 0) {
        // Refuse overwriting symlinks, directories, FIFOs, or device nodes.
        return !S_ISREG(st.st_mode);
    }
    return errno != ENOENT;
}

}  // namespace

core::Result<CrashReportSummary> BuildCrashReportSummary(
    const DiagnosticViewerModel& viewer,
    const HardwareInfoView* hardware_view,
    std::size_t max_bytes) {
    if (max_bytes == 0 || max_bytes > kMaxCrashReportTextBytes) {
        return core::Result<CrashReportSummary>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Crash report byte limit out of bounds"));
    }

    CrashReportSummary summary;
    summary.total_events = viewer.rows.size();
    for (const auto& row : viewer.rows) {
        const std::string sev = ToLowerAscii(row.severity);
        if (sev == "error" || sev == "fatal" || sev == "critical") {
            ++summary.error_count;
        } else if (sev == "warning" || sev == "warn") {
            ++summary.warning_count;
        } else {
            ++summary.info_count;
        }
    }

    std::ostringstream out;
    out << "Adamz Recovery Diagnostic Report\n"
        << "Note: sensitive tokens must remain redacted before sharing.\n\n";
    if (hardware_view != nullptr) {
        std::string safe_headline;
        const std::vector<std::uint8_t> headline_bytes(hardware_view->headline.begin(),
                                                        hardware_view->headline.end());
        if (!adamz::diagnostics::RedactRomDiagnosticPayload(headline_bytes, 1024,
                                                              &safe_headline)) {
            safe_headline = "withheld";
        }
        out << "Device: " << safe_headline
            << " (" << (hardware_view->identity_verified ? "verified" : "unverified") << ")\n";
    }
    out << "Events: " << summary.total_events
        << " (errors=" << summary.error_count
        << ", warnings=" << summary.warning_count
        << ", info=" << summary.info_count << ")\n\n";

    std::string body = out.str();
    bool truncated = false;
    for (const auto& row : viewer.rows) {
        const auto redact = [](const std::string& value, std::string* safe) {
            const std::vector<std::uint8_t> bytes(value.begin(), value.end());
            return adamz::diagnostics::RedactRomDiagnosticPayload(bytes, 4096, safe);
        };
        std::string safe_severity, safe_source, safe_code, safe_summary;
        if (!redact(row.severity, &safe_severity) || !redact(row.source, &safe_source) ||
            !redact(row.code, &safe_code) || !redact(row.summary, &safe_summary)) {
            safe_severity = "REDACTED";
            safe_source = "REDACTED";
            safe_code = "REDACTED";
            safe_summary = "Sensitive diagnostic fields withheld";
        }
        std::ostringstream line;
        line << "#" << row.sequence << " [" << safe_severity << "] "
             << safe_source << " " << safe_code << ": " << safe_summary << "\n";
        const std::string entry = line.str();
        if (body.size() + entry.size() + 32 > max_bytes) {
            truncated = true;
            break;
        }
        body += entry;
    }
    if (truncated && body.size() + 24 <= max_bytes) {
        body += "[report truncated]\n";
    }
    if (body.size() > max_bytes) {
        return core::Result<CrashReportSummary>::Failure(
            MakeError(core::ErrorCode::kStorageFull, "Report header exceeds configured limit"));
    }

    summary.formatted_text = std::move(body);
    return core::Result<CrashReportSummary>::Success(std::move(summary));
}

core::Result<bool> ExportCrashReportFile(const std::string& destination_path,
                                         const std::string& report_content,
                                         bool user_confirmed) {
    if (!user_confirmed) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "User confirmation is required to export crash report"));
    }
    if (destination_path.empty() || report_content.empty() ||
        report_content.size() > kMaxCrashReportTextBytes) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      "Report destination or content size is invalid"));
    }
    if (IsUnsafeDestination(destination_path)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPolicyDenied,
                      "Destination is not a safe regular file path"));
    }

    const std::vector<std::uint8_t> raw_bytes(report_content.begin(), report_content.end());
    std::string safe_content;
    if (!adamz::diagnostics::RedactRomDiagnosticPayload(
            raw_bytes, kMaxCrashReportTextBytes, &safe_content) || safe_content.empty()) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument,
                      "Crash report could not be safely redacted within the configured limit"));
    }

    std::string tmpl = destination_path + ".tmp.XXXXXX";
    std::vector<char> temp_path(tmpl.begin(), tmpl.end());
    temp_path.push_back('\0');
    const int fd = mkstemp(temp_path.data());
    if (fd < 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to create temporary report file"));
    }
    const std::string actual_temp(temp_path.data());
    const int flags = fcntl(fd, F_GETFD);
    const bool write_ok = flags >= 0 && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0 &&
                          fchmod(fd, S_IRUSR | S_IWUSR) == 0 &&
                          WriteAll(fd, safe_content.data(), safe_content.size()) &&
                          fsync(fd) == 0;
    const bool close_ok = close(fd) == 0;
    bool committed = write_ok && close_ok && link(actual_temp.c_str(), destination_path.c_str()) == 0 &&
                      unlink(actual_temp.c_str()) == 0;
    if (committed) {
        const int dir_fd = open(ParentDirectory(destination_path).c_str(),
                                O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
        committed = dir_fd >= 0 && fsync(dir_fd) == 0;
        if (dir_fd >= 0) close(dir_fd);
    }
    if (!committed) {
        // adamz-audit-allow: SA-SYS-001 reason=best-effort temp cleanup on already-failed export
        (void)unlink(actual_temp.c_str());
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kIoFailure, "Failed to commit crash report export"));
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::ui
