#pragma once

#include "adamz/diagnostics/rom_diagnostic_record.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace adamz::diagnostics {

// One immutable AZDR record per file. The caller must provide an already
// mounted, trusted, owner-private directory. This class never mounts storage.
class PosixRomDiagnosticSpool final {
public:
    static constexpr std::uint64_t kDefaultMaxBytes = 2ULL * 1024ULL * 1024ULL;
    static constexpr std::size_t kMaxRecords = 4096;
    explicit PosixRomDiagnosticSpool(std::string directory_path, std::uint64_t max_bytes = kDefaultMaxBytes);
    bool Initialize();
    // Idempotent for byte-identical record IDs; conflicting reuse fails.
    bool Append(const RomDiagnosticRecord& record);
    // Validates every matching file. Any malformed/untrusted entry fails
    // closed and clears output; max_records is clamped to 4096.
    bool ReadAll(std::vector<RomDiagnosticRecord>* records,
                 std::size_t max_records = 4096);

private:
    std::string directory_path_;
    std::uint64_t max_bytes_;
    std::mutex mutex_;
    bool initialized_{false};
};

}  // namespace adamz::diagnostics
