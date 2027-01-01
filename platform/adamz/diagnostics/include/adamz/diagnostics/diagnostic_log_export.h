#pragma once
#include "adamz/diagnostics/boot_diagnostics.h"
#include "adamz/diagnostics/rom_diagnostic_record.h"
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
// Applies bounded best-effort redaction to ROM payloads before display.
// This is defense-in-depth, not a guarantee for arbitrary vendor log formats.
bool RedactRomDiagnosticPayload(const std::vector<std::uint8_t>& payload,
                                std::size_t max_output_bytes, std::string* output);
// Exports ROM record metadata only. Raw payload, build fingerprint and install
// identity are deliberately excluded until a reviewed payload-redaction format
// exists. Callers must obtain explicit user confirmation before exposing it.
bool ExportRomDiagnosticMetadataJson(
    const std::vector<RomDiagnosticRecord>& records,
    const DiagnosticExportOptions& options, std::string* output);
}  // namespace adamz::diagnostics
