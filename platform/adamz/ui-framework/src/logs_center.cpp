#include "adamz/ui/logs_center.h"

#include <algorithm>

namespace adamz::ui {

adamz::diagnostics::DiagnosticLogQuery LogsCenterPresenter::BuildEventQuery(
        const LogsCenterOptions& options) const {
    adamz::diagnostics::DiagnosticLogQuery query;
    query.limit = options.row_limit;
    using Filter = LogsCenterFilter;
    using Severity = adamz::diagnostics::DiagnosticSeverity;
    switch (options.filter) {
        case Filter::kErrorsAndCritical:
            query.filter_min_severity = true;
            query.min_severity = Severity::kError;
            break;
        case Filter::kBootSessions:
            query.boot_session_id = options.search_text;
            break;
        case Filter::kTextSearch:
            query.text = options.search_text;
            break;
        case Filter::kAll:
        case Filter::kRomFailures:
            break;
    }
    return query;
}

bool LogsCenterPresenter::Refresh(const LogsCenterOptions& options,
                                   DiagnosticViewerModel* events,
                                   RomDiagnosticViewerModel* rom_records) {
    if (events == nullptr || options.row_limit == 0) return false;
    if (!viewer_.Refresh(BuildEventQuery(options), options.row_limit, events))
        return false;
    if (rom_records == nullptr) return true;
    if (options.filter == LogsCenterFilter::kRomFailures ||
        options.filter == LogsCenterFilter::kBootSessions) {
        adamz::diagnostics::RomDiagnosticArchiveQuery query;
        query.limit = options.row_limit;
        if (options.filter == LogsCenterFilter::kRomFailures) {
            query.filter_type = true;
            query.type = adamz::diagnostics::RomDiagnosticRecordType::kBootFailure;
        } else {
            query.boot_session_id = options.search_text;
        }
        // ROM archive records are optional (the archive may not be configured);
        // a missing or unreadable ROM view never hides recovery events.
        if (!viewer_.RefreshRomRecords(query, rom_records)) *rom_records = {};
        return true;
    }
    *rom_records = {};
    return true;
}

bool LogsCenterPresenter::SelectEvent(std::size_t row_index,
                                      DiagnosticViewerModel* model) const {
    return viewer_.Select(row_index, model);
}

bool LogsCenterPresenter::SelectRomRecord(
        std::size_t row_index, RomDiagnosticViewerModel* model) const {
    return viewer_.SelectRomRecord(row_index, model);
}

bool LogsCenterPresenter::Export(
        const LogsCenterOptions& options,
        const adamz::diagnostics::DiagnosticExportOptions& export_options,
        bool user_confirmed,
        adamz::diagnostics::PosixDiagnosticExportWriter& writer,
        const std::string& filename,
        std::string* json) const {
    if (json == nullptr) return false;
    json->clear();
    if (!user_confirmed) return false;
    std::string rendered;
    if (options.filter == LogsCenterFilter::kRomFailures ||
        options.filter == LogsCenterFilter::kBootSessions) {
        adamz::diagnostics::RomDiagnosticArchiveQuery rom_query;
        rom_query.limit = options.row_limit;
        if (options.filter == LogsCenterFilter::kRomFailures) {
            rom_query.filter_type = true;
            rom_query.type = adamz::diagnostics::RomDiagnosticRecordType::kBootFailure;
        } else {
            rom_query.boot_session_id = options.search_text;
        }
        if (!service_.ExportRomMetadataJson(rom_query, export_options, &rendered) ||
            !writer.WriteJson(filename, rendered, true)) return false;
    } else {
        if (!service_.ExportRecentJson(BuildEventQuery(options), options.row_limit,
                                       export_options, &rendered) ||
            !writer.WriteJson(filename, rendered, true)) return false;
    }
    *json = std::move(rendered);
    return true;
}

}  // namespace adamz::ui
