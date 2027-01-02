#include "adamz/diagnostics/rom_diagnostics_capture.h"
#include <algorithm>
namespace adamz::diagnostics {
namespace {
bool SafeFilename(const std::string& name) {
    if (name.empty() || name.size() > 255 || name == "." || name == "..") return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}
bool IsServiceFailure(const std::string& line) {
    return (line.find("init: Service") != std::string::npos &&
            line.find("exited") != std::string::npos) ||
           (line.find("service ") != std::string::npos &&
            line.find("died") != std::string::npos);
}
}
bool BuildFileCapturePayload(const std::string& filename, std::int64_t mtime,
    std::uint64_t declared_size, const std::vector<std::uint8_t>& contents,
    std::size_t max_payload, std::vector<std::uint8_t>* payload) {
    if (!payload) return false;
    payload->clear();
    if (!SafeFilename(filename) || mtime < 0 || declared_size != contents.size()) return false;
    const std::string prefix = "file=" + filename + ";mtime=" +
        std::to_string(mtime) + ";size=" + std::to_string(declared_size) + "\n";
    if (prefix.size() > max_payload || contents.size() > max_payload - prefix.size()) return false;
    payload->reserve(prefix.size() + contents.size());
    payload->insert(payload->end(), prefix.begin(), prefix.end());
    payload->insert(payload->end(), contents.begin(), contents.end());
    return true;
}
bool ExtractServiceFailureLines(const std::string& log_text,
    std::size_t max_output_bytes, std::vector<std::uint8_t>* failures) {
    if (!failures) return false;
    failures->clear();
    std::size_t start = 0;
    while (start < log_text.size()) {
        const std::size_t end = log_text.find('\n', start);
        const std::size_t length = (end == std::string::npos ? log_text.size() : end) - start;
        const std::string line = log_text.substr(start, length);
        if (IsServiceFailure(line)) {
            if (length + 1U > max_output_bytes - std::min(max_output_bytes, failures->size())) break;
            failures->insert(failures->end(), line.begin(), line.end());
            failures->push_back('\n');
        }
        if (end == std::string::npos) break;
        start = end + 1U;
    }
    return true;
}
}  // namespace adamz::diagnostics
