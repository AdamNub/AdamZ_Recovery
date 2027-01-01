#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::remote {

// --- ADB Sideload Controller ---

enum class AdbSideloadState {
    kIdle,
    kAwaitingHost,
    kReceiving,
    kVerifying,
    kCompleted,
    kCancelled,
    kFailed,
};

struct AdbSideloadStatus {
    AdbSideloadState state{AdbSideloadState::kIdle};
    std::uint64_t bytes_received{0};
    std::uint64_t max_bytes{0};
    std::string detail;
};

class IAdbSideloadBackend {
public:
    virtual ~IAdbSideloadBackend() = default;
    virtual core::Result<bool> StartListener(std::uint64_t max_package_bytes) = 0;
    virtual core::Result<bool> Cancel() = 0;
};

// Recovery-side ADB sideload state & authorization coordinator.
// Never spawns adbd or invokes shell commands directly.
class AdbSideloadController final {
public:
    explicit AdbSideloadController(IAdbSideloadBackend& backend,
                                   std::uint64_t max_package_bytes = 8ULL * 1024ULL * 1024ULL * 1024ULL);

    core::Result<bool> Start(bool capability_supported, bool user_confirmed);
    core::Result<bool> ReportProgress(std::uint64_t bytes_received);
    core::Result<bool> MarkVerifying();
    core::Result<bool> Complete(bool success, const std::string& detail);
    core::Result<bool> Cancel();
    const AdbSideloadStatus& Status() const noexcept { return status_; }

private:
    IAdbSideloadBackend& backend_;
    std::uint64_t max_package_bytes_;
    AdbSideloadStatus status_;
};

// --- MTP Session Controller ---

enum class MtpAccessMode {
    kDisabled,
    kReadOnly,
    kReadWrite,
};

struct MtpSessionStatus {
    bool active{false};
    MtpAccessMode mode{MtpAccessMode::kDisabled};
    std::string location_id;
};

class IMtpBackend {
public:
    virtual ~IMtpBackend() = default;
    virtual core::Result<bool> Enable(const std::string& location_id, MtpAccessMode mode) = 0;
    virtual core::Result<bool> Disable() = 0;
};

// Policy-checked MTP controller. Defaults to read-only access; read-write MTP
// requires explicit writable-mount evidence and user confirmation.
class MtpSessionController final {
public:
    explicit MtpSessionController(IMtpBackend& backend);

    core::Result<bool> Enable(const std::string& location_id,
                              MtpAccessMode mode,
                              bool capability_supported,
                              bool location_writable,
                              bool user_confirmed);
    core::Result<bool> Disable();
    const MtpSessionStatus& Status() const noexcept { return status_; }

private:
    IMtpBackend& backend_;
    MtpSessionStatus status_;
};

// --- Controlled Recovery Terminal Policy ---

enum class TerminalPermission {
    kReadOnly,
    kElevated,
};

struct TerminalDecision {
    bool allowed{false};
    bool requires_elevated{false};
    std::vector<std::string> argv;
    std::string reason;
};

// Deny-by-default command validator for an integrated recovery terminal.
// Rejects shell metacharacters and chaining; allows only explicit safe commands.
// Does NOT execute any command.
class RecoveryTerminalPolicy final {
public:
    TerminalDecision Evaluate(const std::string& command_line,
                              TerminalPermission permission) const;
};

}  // namespace adamz::remote
