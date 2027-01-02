#pragma once

#include "adamz/diagnostics/boot_diagnostics.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace adamz::diagnostics {

// POSIX append-only store. The caller must supply an already-mounted,
// trusted directory dedicated to diagnostics. It never creates/mounts a
// partition. At capacity it atomically removes oldest complete records only.
class PosixBootDiagnosticsStore final : public IBootDiagnosticsStore {
public:
    static constexpr std::uint64_t kDefaultMaxFileBytes = 2ULL * 1024ULL * 1024ULL;
    // Upper bound on frames decoded into memory in a single read (matches the
    // retention manager's 4,096 complete-record scan bound).
    static constexpr std::size_t kMaxReadableEvents = 4096;
    explicit PosixBootDiagnosticsStore(
        std::string directory_path,
        std::uint64_t max_file_bytes = kDefaultMaxFileBytes);
    bool Initialize();
    bool Append(const BootDiagnosticEvent& event) override;
    // Returns the newest records from the active file.
    // max_events is clamped to kMaxReadableEvents; output is cleared on failure.
    bool ReadRecent(std::size_t max_events,
                    std::vector<BootDiagnosticEvent>* events);
    // Returns every retained complete record in append order so query filters
    // can see the full archive rather than only the newest window.
    bool ReadAll(std::vector<BootDiagnosticEvent>* events);

private:
    bool ReadValidatedLocked(std::vector<BootDiagnosticEvent>* events);
    std::string directory_path_;
    std::uint64_t max_file_bytes_;
    std::mutex mutex_;
    bool initialized_{false};
};

}  // namespace adamz::diagnostics
