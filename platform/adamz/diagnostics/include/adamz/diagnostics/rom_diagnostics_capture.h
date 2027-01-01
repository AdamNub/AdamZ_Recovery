#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
namespace adamz::diagnostics {
bool BuildFileCapturePayload(const std::string& filename, std::int64_t mtime,
    std::uint64_t declared_size, const std::vector<std::uint8_t>& contents,
    std::size_t max_payload, std::vector<std::uint8_t>* payload);
bool ExtractServiceFailureLines(const std::string& log_text,
    std::size_t max_output_bytes, std::vector<std::uint8_t>* failures);
}  // namespace adamz::diagnostics
