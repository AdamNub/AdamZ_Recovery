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

struct RomDiagnosticViewerRow {
    std::size_t index{0};
    std::uint64_t timestamp_unix_ms{0};
    std::string record_id;
    std::string install_id;
    std::string boot_session_id;
    std::string fingerprint;
    std::string type;
    std::string source;
    std::size_t payload_bytes{0};
};
struct RomDiagnosticViewerModel {
    std::vector<RomDiagnosticViewerRow> rows;
    std::size_t selected_index{0};
    bool has_selection{false};
    std::string detail;
};

struct DiagnosticViewerModel {
    std::vector<DiagnosticViewerRow> rows;
    std::size_t selected_index{0};
    bool has_selection{false};
    std::string detail;
};

class DiagnosticViewerPresenter final {
public:
    explicit DiagnosticViewerPresenter(adamz::diagnostics::DiagnosticLogService& service)
        : service_(service) {}

    bool Refresh(const adamz::diagnostics::DiagnosticLogQuery& query,
                 std::size_t read_limit, DiagnosticViewerModel* model);
    bool Select(std::size_t row_index, DiagnosticViewerModel* model) const;
    bool RefreshRomRecords(const adamz::diagnostics::RomDiagnosticArchiveQuery& query,
                           RomDiagnosticViewerModel* model);
    bool SelectRomRecord(std::size_t row_index, RomDiagnosticViewerModel* model) const;
    // ROM export contains metadata only; raw payload is never exported by this API.
    bool ExportRomMetadata(const adamz::diagnostics::RomDiagnosticArchiveQuery& query,
                           const adamz::diagnostics::DiagnosticExportOptions& options,
                           bool user_confirmed, std::string* json) const;

    bool Export(const adamz::diagnostics::DiagnosticLogQuery& query,
                std::size_t read_limit,
                const adamz::diagnostics::DiagnosticExportOptions& options,
                bool user_confirmed, std::string* json) const;

private:
    adamz::diagnostics::DiagnosticLogService& service_;
    std::vector<adamz::diagnostics::BootDiagnosticEvent> events_;
    std::vector<adamz::diagnostics::RomDiagnosticRecord> rom_records_;
};

}  // namespace adamz::ui
