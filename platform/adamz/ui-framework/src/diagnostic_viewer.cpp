#include "adamz/ui/diagnostic_viewer.h"

#include <sstream>
#include <utility>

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
    row.session_id = adamz::diagnostics::RedactDiagnosticText(event.boot_session_id);
    row.severity = SeverityName(event.severity);
    row.source = SourceName(event.source);
    row.code = adamz::diagnostics::RedactDiagnosticText(event.code);
    row.summary = adamz::diagnostics::RedactDiagnosticText(event.summary);
    return row;
}
std::string MakeDetail(const adamz::diagnostics::BootDiagnosticEvent& event) {
    std::ostringstream out;
    out << "Event #" << event.sequence
        << "\nTimestamp: " << event.timestamp_unix_seconds
        << "\nBoot session: " << adamz::diagnostics::RedactDiagnosticText(event.boot_session_id)
        << "\nSeverity: " << SeverityName(event.severity)
        << "\nSource: " << SourceName(event.source)
        << "\nCode: " << adamz::diagnostics::RedactDiagnosticText(event.code)
        << "\n\n" << adamz::diagnostics::RedactDiagnosticText(event.summary);
    return out.str();
}
const char* RomTypeName(adamz::diagnostics::RomDiagnosticRecordType type) {
    using adamz::diagnostics::RomDiagnosticRecordType;
    switch (type) {
        case RomDiagnosticRecordType::kBootStart: return "Boot start";
        case RomDiagnosticRecordType::kBootComplete: return "Boot complete";
        case RomDiagnosticRecordType::kBootFailure: return "Boot failure";
        case RomDiagnosticRecordType::kLogSnapshot: return "Log snapshot";
        case RomDiagnosticRecordType::kTombstone: return "Tombstone";
        case RomDiagnosticRecordType::kServiceFailure: return "Service failure";
        case RomDiagnosticRecordType::kPstoreReference: return "Pstore reference";
        case RomDiagnosticRecordType::kAgentStatus: return "Agent status";
    }
    return "Unknown";
}
}  // namespace

bool DiagnosticViewerPresenter::RefreshRomRecords(
    const adamz::diagnostics::RomDiagnosticArchiveQuery& query,
    RomDiagnosticViewerModel* model) {
    if (model == nullptr) return false;
    *model = {};
    rom_records_.clear();
    if (!service_.QueryRomRecords(query, &rom_records_)) return false;
    model->rows.reserve(rom_records_.size());
    for (std::size_t i = 0; i < rom_records_.size(); ++i) {
        const auto& record = rom_records_[i];
        RomDiagnosticViewerRow row;
        row.index = i;
        row.timestamp_unix_ms = record.timestamp_unix_ms;
        row.record_id = record.record_id;
        row.install_id = record.rom_install_id;
        row.boot_session_id = record.boot_session_id;
        row.fingerprint = record.rom_fingerprint;
        row.type = RomTypeName(record.type);
        row.source = record.source;
        row.payload_bytes = record.payload.size();
        model->rows.push_back(std::move(row));
    }
    return true;
}
bool DiagnosticViewerPresenter::SelectRomRecord(
    std::size_t row_index, RomDiagnosticViewerModel* model) const {
    if (model == nullptr || row_index >= rom_records_.size() ||
        row_index >= model->rows.size()) return false;
    const auto& record = rom_records_[row_index];
    std::ostringstream out;
    out << "ROM diagnostic record: " << record.record_id
        << "\nTimestamp (ms): " << record.timestamp_unix_ms
        << "\nROM install: [WITHHELD]"
        << "\nFingerprint: [WITHHELD]"
        << "\nBoot session: " << record.boot_session_id
        << "\nSequence: " << record.sequence
        << "\nType: " << RomTypeName(record.type)
        << "\nSource: " << record.source
        << "\nPayload bytes: " << record.payload.size();
    std::string safe_payload;
    if (adamz::diagnostics::RedactRomDiagnosticPayload(record.payload, 64 * 1024, &safe_payload))
        out << "\n\nRedacted payload (best-effort):\n" << safe_payload;
    else out << "\n\nPayload withheld (redaction or output bound failed).";
    model->selected_index = row_index;
    model->has_selection = true;
    model->detail = out.str();
    return true;
}
bool DiagnosticViewerPresenter::ExportRomMetadata(
    const adamz::diagnostics::RomDiagnosticArchiveQuery& query,
    const adamz::diagnostics::DiagnosticExportOptions& options,
    bool user_confirmed, std::string* json) const {
    if (json == nullptr) return false;
    json->clear();
    if (!user_confirmed) return false;
    return service_.ExportRomMetadataJson(query, options, json);
}
bool DiagnosticViewerPresenter::Refresh(
    const adamz::diagnostics::DiagnosticLogQuery& query, std::size_t read_limit,
    DiagnosticViewerModel* model) {
    if (model == nullptr) return false;
    *model = {};
    events_.clear();
    if (!service_.QueryRecent(query, read_limit, &events_)) return false;
    model->rows.reserve(events_.size());
    for (std::size_t i = 0; i < events_.size(); ++i) model->rows.push_back(MakeRow(events_[i], i));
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
