#include "adamz/diagnostics/diagnostic_log_service.h"

#include <algorithm>

namespace adamz::diagnostics {
namespace {
constexpr std::size_t kMaximumReadEvents =
    PosixBootDiagnosticsStore::kMaxReadableEvents;
}

bool DiagnosticLogService::QueryRecent(const DiagnosticLogQuery& query,
                                       std::size_t read_limit,
                                       std::vector<BootDiagnosticEvent>* events) {
    if (events == nullptr || read_limit == 0) {
        if (events != nullptr) events->clear();
        return false;
    }
    events->clear();
    // Filters must see the full retained journal, not only the newest 1000
    // events; otherwise older matching diagnostics become unsearchable.
    std::vector<BootDiagnosticEvent> retained;
    if (!store_.ReadAll(&retained)) {
        return false;
    }
    *events = FilterDiagnosticEvents(retained, query);
    const std::size_t cap = std::min(read_limit, kMaximumReadEvents);
    if (events->size() > cap) events->resize(cap);
    return true;
}

bool DiagnosticLogService::ExportRecentJson(const DiagnosticLogQuery& query,
                                            std::size_t read_limit,
                                            const DiagnosticExportOptions& options,
                                            std::string* output) {
    if (output == nullptr) return false;
    output->clear();
    std::vector<BootDiagnosticEvent> selected;
    if (!QueryRecent(query, read_limit, &selected)) return false;
    return ExportDiagnosticEventsJson(selected, options, output);
}

bool DiagnosticLogService::ExportRecentJsonTo(
        const DiagnosticLogQuery& query, std::size_t read_limit,
        const DiagnosticExportOptions& options, bool user_confirmed,
        PosixDiagnosticExportWriter& writer, const std::string& filename) {
    if (!user_confirmed) return false;
    std::string json;
    if (!ExportRecentJson(query, read_limit, options, &json)) return false;
    return writer.WriteJson(filename, json, true);
}

bool DiagnosticLogService::QueryRomRecords(
        const RomDiagnosticArchiveQuery& query,
        std::vector<RomDiagnosticRecord>* records) const {
    if (records == nullptr) return false;
    records->clear();
    return rom_reader_ != nullptr && rom_reader_->Query(query, records);
}

bool DiagnosticLogService::ExportRomMetadataJson(
        const RomDiagnosticArchiveQuery& query,
        const DiagnosticExportOptions& options, std::string* output) const {
    if (output == nullptr) return false;
    output->clear();
    std::vector<RomDiagnosticRecord> records;
    if (!QueryRomRecords(query, &records)) return false;
    return ExportRomDiagnosticMetadataJson(records, options, output);
}

bool DiagnosticLogService::ExportRomMetadataJsonTo(
        const RomDiagnosticArchiveQuery& query,
        const DiagnosticExportOptions& options, bool user_confirmed,
        PosixDiagnosticExportWriter& writer, const std::string& filename) const {
    if (!user_confirmed) return false;
    std::string json;
    if (!ExportRomMetadataJson(query, options, &json)) return false;
    return writer.WriteJson(filename, json, true);
}

}  // namespace adamz::diagnostics
