#include "adamz/ui/diagnostic_viewer.h"

#include <sstream>

namespace adamz::ui {
namespace {
const char* SeverityName(adamz::diagnostics::DiagnosticSeverity value) {
    using adamz::diagnostics::DiagnosticSeverity;
    switch (value) {
        case DiagnosticSeverity::kInfo: return "Info";
        case DiagnosticSeverity::kWarning: return "Warning";
        case DiagnosticSeverity::kError: return "Error";
        case DiagnosticSeverity::kCritical: return "Critical";
    }
    return "Unknown";
}

const char* SourceName(adamz::diagnostics::DiagnosticSource value) {
    using adamz::diagnostics::DiagnosticSource;
    switch (value) {
        case DiagnosticSource::kRecoveryStartup: return "Recovery";
        case DiagnosticSource::kKernel: return "Kernel";
        case DiagnosticSource::kPstore: return "Pstore";
        case DiagnosticSource::kInit: return "Init";
        case DiagnosticSource::kMount: return "Mount";
        case DiagnosticSource::kBackup: return "Backup";
        case DiagnosticSource::kRestore: return "Restore";
        case DiagnosticSource::kInstall: return "Install";
        case DiagnosticSource::kDevice: return "Device";
        case DiagnosticSource::kWatchdog: return "Watchdog";
        case DiagnosticSource::kOther: return "Other";
    }
    return "Unknown";
}

DiagnosticViewerRow MakeRow(const adamz::diagnostics::BootDiagnosticEvent& event,
                             std::size_t index) {
    DiagnosticViewerRow row;
    row.index = index;
    row.sequence = event.sequence;
    row.timestamp_unix_seconds = event.timestamp_unix_seconds;
    row.session_id = event.boot_session_id;
    row.severity = SeverityName(event.severity);
    row.source = SourceName(event.source);
    row.code = event.code;
    row.summary = event.summary;
    return row;
}

std::string MakeDetail(const adamz::diagnostics::BootDiagnosticEvent& event) {
    std::ostringstream out;
    out << "Event #" << event.sequence
        << "\nTimestamp: " << event.timestamp_unix_seconds
        << "\nBoot session: " << event.boot_session_id
        << "\nSeverity: " << SeverityName(event.severity)
        << "\nSource: " << SourceName(event.source)
        << "\nCode: " << event.code
        << "\n\n" << event.summary;
    return out.str();
}
}  // namespace

bool DiagnosticViewerPresenter::Refresh(
    const adamz::diagnostics::DiagnosticLogQuery& query, std::size_t read_limit,
    DiagnosticViewerModel* model) {
    if (model == nullptr) return false;
    *model = {};
    events_.clear();
    if (!service_.QueryRecent(query, read_limit, &events_)) return false;
    model->rows.reserve(events_.size());
    for (std::size_t i = 0; i < events_.size(); ++i) {
        model->rows.push_back(MakeRow(events_[i], i));
    }
    return true;
}

bool DiagnosticViewerPresenter::Select(std::size_t row_index,
                                       DiagnosticViewerModel* model) const {
    if (model == nullptr || row_index >= events_.size() ||
        row_index >= model->rows.size()) return false;
    model->selected_index = row_index;
    model->has_selection = true;
    model->detail = MakeDetail(events_[row_index]);
    return true;
}

bool DiagnosticViewerPresenter::Export(
    const adamz::diagnostics::DiagnosticLogQuery& query, std::size_t read_limit,
    const adamz::diagnostics::DiagnosticExportOptions& options,
    bool user_confirmed, std::string* json) const {
    if (json == nullptr) return false;
    json->clear();
    if (!user_confirmed) return false;
    return service_.ExportRecentJson(query, read_limit, options, json);
}

}  // namespace adamz::ui
