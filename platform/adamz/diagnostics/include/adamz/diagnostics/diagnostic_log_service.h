#pragma once

#include "adamz/diagnostics/diagnostic_log_export.h"
#include "adamz/diagnostics/diagnostic_log_query.h"
#include "adamz/diagnostics/posix_boot_diagnostics_store.h"
#include "adamz/diagnostics/posix_diagnostic_export_writer.h"
#include "adamz/diagnostics/posix_rom_diagnostic_archive_reader.h"

#include <cstddef>
#include <string>
#include <vector>

namespace adamz::diagnostics {

// UI-neutral read/query/export facade. Export only formats data; it never writes,
// shares, uploads or transmits it. The presentation layer must obtain explicit
// user confirmation and choose a trusted destination before exporting.
class DiagnosticLogService final {
public:
    explicit DiagnosticLogService(PosixBootDiagnosticsStore& store,
                                  PosixRomDiagnosticArchiveReader* rom_reader = nullptr)
        : store_(store), rom_reader_(rom_reader) {}

    bool QueryRecent(const DiagnosticLogQuery& query, std::size_t read_limit,
                     std::vector<BootDiagnosticEvent>* events);
    bool ExportRecentJson(const DiagnosticLogQuery& query, std::size_t read_limit,
                          const DiagnosticExportOptions& options, std::string* output);
    // Formats and atomically publishes a redacted JSON export to a caller-
    // supplied private destination after explicit confirmation.
    bool ExportRecentJsonTo(const DiagnosticLogQuery& query, std::size_t read_limit,
                            const DiagnosticExportOptions& options,
                            bool user_confirmed,
                            PosixDiagnosticExportWriter& writer,
                            const std::string& filename);
    bool QueryRomRecords(const RomDiagnosticArchiveQuery& query,
                         std::vector<RomDiagnosticRecord>* records) const;
    bool ExportRomMetadataJson(const RomDiagnosticArchiveQuery& query,
                               const DiagnosticExportOptions& options,
                               std::string* output) const;
    bool ExportRomMetadataJsonTo(const RomDiagnosticArchiveQuery& query,
                                 const DiagnosticExportOptions& options,
                                 bool user_confirmed,
                                 PosixDiagnosticExportWriter& writer,
                                 const std::string& filename) const;

private:
    PosixBootDiagnosticsStore& store_;
    PosixRomDiagnosticArchiveReader* rom_reader_;
};

}  // namespace adamz::diagnostics
