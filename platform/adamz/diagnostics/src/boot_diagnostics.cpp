#include "adamz/diagnostics/boot_diagnostics.h"

#include <limits>

namespace adamz::diagnostics {

bool BootDiagnosticsRecorder::SafeText(const std::string& value,
                                       std::size_t maximum) {
    if (value.empty() || value.size() > maximum) return false;
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7f) return false;
    }
    return true;
}

bool BootDiagnosticsRecorder::BeginSession(const std::string& boot_session_id) {
    if (!SafeText(boot_session_id, 96)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    session_id_ = boot_session_id;
    next_sequence_ = 1;
    active_ = true;
    return true;
}

bool BootDiagnosticsRecorder::Record(DiagnosticSeverity severity,
                                     DiagnosticSource source,
                                     const std::string& code,
                                     const std::string& summary) {
    if (!SafeText(code, 96) || !SafeText(summary, 512)) return false;
    if (static_cast<unsigned>(severity) >
            static_cast<unsigned>(DiagnosticSeverity::kCritical) ||
        static_cast<unsigned>(source) >
            static_cast<unsigned>(DiagnosticSource::kOther)) return false;

    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || next_sequence_ == std::numeric_limits<std::uint64_t>::max())
        return false;

    BootDiagnosticEvent event;
    event.sequence = next_sequence_;
    event.timestamp_unix_seconds = clock_.NowUnixSeconds();
    event.boot_session_id = session_id_;
    event.severity = severity;
    event.source = source;
    event.code = code;
    event.summary = summary;
    if (event.timestamp_unix_seconds == 0) return false;
    bool appended = false;
    try {
        appended = store_.Append(event);
    } catch (...) {
        appended = false;
    }
    if (!appended) {
        // A failed durable append may mean the bounded store is full or the
        // persistent destination is unavailable. Stop this session rather
        // than repeatedly attempting writes or silently dropping later events.
        active_ = false;
        return false;
    }
    ++next_sequence_;
    return true;
}

bool BootDiagnosticsRecorder::active() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_;
}

}  // namespace adamz::diagnostics
