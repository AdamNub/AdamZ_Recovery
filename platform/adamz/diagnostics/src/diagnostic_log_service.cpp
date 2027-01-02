#include "adamz/diagnostics/diagnostic_log_service.h"

#include <algorithm>

namespace adamz::diagnostics {
namespace {
constexpr std::size_t kMaximumReadEvents = 1000;
}

bool DiagnosticLogService::QueryRecent(const DiagnosticLogQuery& query,
                                       std::size_t read_limit,
                                       std::vector<BootDiagnosticEvent>* events) {
    if (events == nullptr || read_limit == 0) {
        if (events != nullptr) events->clear();
        return false;
    }
    events->clear();
    std::vector<BootDiagnosticEvent> recent;
    if (!store_.ReadRecent(std::min(read_limit, kMaximumReadEvents), &recent)) {
        return false;
    }
    *events = FilterDiagnosticEvents(recent, query);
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

}  // namespace adamz::diagnostics
