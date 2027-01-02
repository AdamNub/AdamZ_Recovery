#pragma once

#include "adamz/diagnostics/boot_diagnostics.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace adamz::diagnostics {

// Optional, conjunctive filters for the bounded event set returned by the store.
// Time bounds are inclusive. A zero limit means no additional result cap.
struct DiagnosticLogQuery {
    bool filter_severity{false};
    DiagnosticSeverity severity{DiagnosticSeverity::kInfo};
    bool filter_min_severity{false};
    DiagnosticSeverity min_severity{DiagnosticSeverity::kInfo};
    bool filter_source{false};
    DiagnosticSource source{DiagnosticSource::kOther};
    std::string boot_session_id;
    std::uint64_t after_timestamp_unix_seconds{0};
    std::uint64_t before_timestamp_unix_seconds{0};
    std::string text;
    std::size_t limit{0};
};

// Case-insensitive ASCII substring search across session ID, event code and summary.
// The function preserves input order and returns a bounded copy.
std::vector<BootDiagnosticEvent> FilterDiagnosticEvents(
        const std::vector<BootDiagnosticEvent>& events,
        const DiagnosticLogQuery& query);

}  // namespace adamz::diagnostics
