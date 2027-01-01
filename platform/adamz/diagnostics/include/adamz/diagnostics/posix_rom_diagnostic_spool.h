#pragma once

#include "adamz/diagnostics/rom_diagnostic_record.h"

#include <mutex>
#include <string>
#include <vector>

namespace adamz::diagnostics {

// One immutable AZDR record per file. The caller must provide an already
// mounted, trusted, owner-private directory. This class never mounts storage.
class PosixRomDiagnosticSpool final {
public:
    explicit PosixRomDiagnosticSpool(std::string directory_path);
    bool Initialize();
    // Idempotent for byte-identical record IDs; conflicting reuse fails.
    bool Append(const RomDiagnosticRecord& record);
    // Validates every matching file. Any malformed/untrusted entry fails
    // closed and clears output; max_records is clamped to 4096.
    bool ReadAll(std::vector<RomDiagnosticRecord>* records,
                 std::size_t max_records = 4096);

private:
    std::string directory_path_;
    std::mutex mutex_;
    bool initialized_{false};
};

}  // namespace adamz::diagnostics
