#pragma once

#include "adamz/diagnostics/boot_diagnostics.h"

#include <mutex>
#include <string>
#include <utility>

namespace adamz::diagnostics {

// POSIX append-only store. The caller must supply an already-mounted,
// trusted directory dedicated to diagnostics. It never creates/mounts a
// partition and keeps at most the active and one rotated file.
class PosixBootDiagnosticsStore final : public IBootDiagnosticsStore {
public:
    explicit PosixBootDiagnosticsStore(std::string directory_path);
    bool Initialize();
    bool Append(const BootDiagnosticEvent& event) override;

private:
    std::string directory_path_;
    std::mutex mutex_;
    bool initialized_{false};
};

}  // namespace adamz::diagnostics
