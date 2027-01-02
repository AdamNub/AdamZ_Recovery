#include "adamz/diagnostics/diagnostic_log_query.h"

#include <algorithm>
#include <cctype>

namespace adamz::diagnostics {
namespace {

bool ContainsInsensitive(const std::string& value, const std::string& needle) {
    if (needle.empty()) return true;
    if (needle.size() > value.size()) return false;
    return std::search(value.begin(), value.end(), needle.begin(), needle.end(),
            [](unsigned char left, unsigned char right) {
                return std::tolower(left) == std::tolower(right);
            }) != value.end();
}

bool Matches(const BootDiagnosticEvent& event, const DiagnosticLogQuery& query) {
    if (query.filter_severity && event.severity != query.severity) return false;
    if (query.filter_min_severity &&
        static_cast<unsigned>(event.severity) <
            static_cast<unsigned>(query.min_severity)) return false;
    if (query.filter_source && event.source != query.source) return false;
    if (!query.boot_session_id.empty() &&
        event.boot_session_id != query.boot_session_id) return false;
    if (query.after_timestamp_unix_seconds != 0 &&
        event.timestamp_unix_seconds < query.after_timestamp_unix_seconds) return false;
    if (query.before_timestamp_unix_seconds != 0 &&
        event.timestamp_unix_seconds > query.before_timestamp_unix_seconds) return false;
    return query.text.empty() ||
           ContainsInsensitive(event.boot_session_id, query.text) ||
           ContainsInsensitive(event.code, query.text) ||
           ContainsInsensitive(event.summary, query.text);
}

}  // namespace

std::vector<BootDiagnosticEvent> FilterDiagnosticEvents(
        const std::vector<BootDiagnosticEvent>& events,
        const DiagnosticLogQuery& query) {
    std::vector<BootDiagnosticEvent> result;
    if (query.limit != 0) result.reserve(std::min(events.size(), query.limit));
    for (const auto& event : events) {
        if (!Matches(event, query)) continue;
        result.push_back(event);
        if (query.limit != 0 && result.size() == query.limit) break;
    }
    return result;
}

}  // namespace adamz::diagnostics
