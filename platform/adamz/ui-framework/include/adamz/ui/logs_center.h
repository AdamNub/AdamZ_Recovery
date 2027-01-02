#pragma once

#include "adamz/ui/diagnostic_viewer.h"

#include <cstddef>
#include <string>

namespace adamz::ui {

enum class LogsCenterFilter {
    kAll,
    kErrorsAndCritical,
    kRomFailures,
    kBootSessions,
    kTextSearch,
};

struct LogsCenterOptions {
    LogsCenterFilter filter{LogsCenterFilter::kAll};
    std::string search_text;
    std::size_t row_limit{1000};
};

// Presentation logic for the Adamz Logs Center page. Keeps filtering, detail
// selection and explicitly confirmed export behind one UI-neutral boundary;
// never performs device I/O except the caller-provided export destination.
class LogsCenterPresenter final {
public:
    explicit LogsCenterPresenter(adamz::diagnostics::DiagnosticLogService& service)
        : viewer_(service), service_(service) {}

    bool Refresh(const LogsCenterOptions& options,
                 DiagnosticViewerModel* events,
                 RomDiagnosticViewerModel* rom_records = nullptr);
    bool SelectEvent(std::size_t row_index, DiagnosticViewerModel* model) const;
    bool SelectRomRecord(std::size_t row_index, RomDiagnosticViewerModel* model) const;
    // Exports the currently selected view after explicit confirmation. JSON
    // redaction is the default; raw ROM payload is never exported.
    bool Export(const LogsCenterOptions& options,
                const adamz::diagnostics::DiagnosticExportOptions& export_options,
                bool user_confirmed,
                adamz::diagnostics::PosixDiagnosticExportWriter& writer,
                const std::string& filename,
                std::string* json) const;

private:
    adamz::diagnostics::DiagnosticLogQuery BuildEventQuery(
        const LogsCenterOptions& options) const;
    DiagnosticViewerPresenter viewer_;
    adamz::diagnostics::DiagnosticLogService& service_;
};

}  // namespace adamz::ui
