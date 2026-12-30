#pragma once

#include "adamz/diagnostics/diagnostic_log_service.h"

#include <cstddef>
#include <string>
#include <vector>

namespace adamz::ui {

struct DiagnosticViewerRow {
    std::size_t index{0};
    std::uint64_t sequence{0};
    std::uint64_t timestamp_unix_seconds{0};
    std::string session_id;
    std::string severity;
    std::string source;
    std::string code;
    std::string summary;
};

struct DiagnosticViewerModel {
    std::vector<DiagnosticViewerRow> rows;
    std::size_t selected_index{0};
    bool has_selection{false};
    std::string detail;
};

// Presentation model for a native recovery diagnostics page. It contains no
// filesystem paths or raw log handles; all reads pass through DiagnosticLogService.
class DiagnosticViewerPresenter final {
public:
    explicit DiagnosticViewerPresenter(adamz::diagnostics::DiagnosticLogService& service)
        : service_(service) {}

    bool Refresh(const adamz::diagnostics::DiagnosticLogQuery& query,
                 std::size_t read_limit, DiagnosticViewerModel* model);
    bool Select(std::size_t row_index, DiagnosticViewerModel* model) const;

    // Confirmation is supplied by the visible UI only after the user approves
    // export. False always rejects and clears output.
    bool Export(const adamz::diagnostics::DiagnosticLogQuery& query,
                std::size_t read_limit,
                const adamz::diagnostics::DiagnosticExportOptions& options,
                bool user_confirmed, std::string* json) const;

private:
    adamz::diagnostics::DiagnosticLogService& service_;
    std::vector<adamz::diagnostics::BootDiagnosticEvent> events_;
};

}  // namespace adamz::ui
