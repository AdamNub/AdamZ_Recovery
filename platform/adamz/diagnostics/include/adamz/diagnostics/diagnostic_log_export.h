#pragma once
#include "adamz/diagnostics/boot_diagnostics.h"
#include <cstddef>
#include <string>
#include <vector>
namespace adamz::diagnostics {
struct DiagnosticExportOptions {
    std::size_t max_events{1000};
    std::size_t max_bytes{256 * 1024};
    bool redact_sensitive_values{true};
};
// Emits a bounded UTF-8 JSON array; only complete events are included.
bool ExportDiagnosticEventsJson(const std::vector<BootDiagnosticEvent>& events,
                                const DiagnosticExportOptions& options,
                                std::string* output);
}  // namespace adamz::diagnostics
