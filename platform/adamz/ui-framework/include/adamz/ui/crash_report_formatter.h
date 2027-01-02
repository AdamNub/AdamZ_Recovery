#pragma once

#include <cstddef>
#include <string>

#include "adamz/core/types.h"
#include "adamz/ui/diagnostic_viewer.h"
#include "adamz/ui/hardware_info.h"

namespace adamz::ui {

constexpr std::size_t kMaxCrashReportTextBytes = 64 * 1024;

struct CrashReportSummary {
    std::size_t total_events{0};
    std::size_t error_count{0};
    std::size_t warning_count{0};
    std::size_t info_count{0};
    std::string formatted_text;
};

// Builds a bounded, plain-text crash/diagnostic report suitable for display
// in a recovery UI or safe user-confirmed export. Never reads files or injects paths.
core::Result<CrashReportSummary> BuildCrashReportSummary(
    const DiagnosticViewerModel& viewer,
    const HardwareInfoView* hardware_view = nullptr,
    std::size_t max_bytes = kMaxCrashReportTextBytes);

// Re-redacts the supplied report content, then publishes it atomically with owner-only
// permissions (0600) and no-overwrite semantics. Refuses unconfirmed exports, empty or
// oversized payloads, and symlink/existing destinations.
core::Result<bool> ExportCrashReportFile(const std::string& destination_path,
                                         const std::string& report_content,
                                         bool user_confirmed);

}  // namespace adamz::ui
