#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "adamz/remote/transport_controls.h"

namespace adamz::remote {

constexpr std::size_t kMaxTerminalHistory = 64;
constexpr std::size_t kMaxTerminalOutputBytes = 16 * 1024;

struct TerminalHistoryEntry {
    std::uint64_t sequence{0};
    std::uint64_t timestamp_unix_seconds{0};
    std::string command_line;
    TerminalPermission permission{TerminalPermission::kReadOnly};
    bool allowed{false};
    int exit_code{-1};
    bool output_truncated{false};
    std::string output;
};

struct TerminalExecResult {
    int exit_code{0};
    std::string output;
};

// Injected executor for allowlisted argv vectors. Implementations must execute
// argv directly without invoking a shell interpreter and should bound captured
// output before returning; the session applies a second display/history cap.
class ITerminalCommandExecutor {
public:
    virtual ~ITerminalCommandExecutor() = default;
    virtual core::Result<TerminalExecResult> Execute(
        const std::vector<std::string>& argv) = 0;
};

// Controlled recovery terminal session backed by RecoveryTerminalPolicy.
// Enforces command allowlisting, handles built-in help/clear locally, bounds
// command history and output size, and never invokes a shell directly.
class RecoveryTerminalSession final {
public:
    explicit RecoveryTerminalSession(ITerminalCommandExecutor& executor,
                                     std::size_t max_history = kMaxTerminalHistory,
                                     std::size_t max_output_bytes = kMaxTerminalOutputBytes);

    TerminalHistoryEntry Run(const std::string& command_line,
                             TerminalPermission permission,
                             std::uint64_t timestamp_unix_seconds);

    const std::vector<TerminalHistoryEntry>& History() const noexcept { return history_; }
    void ClearHistory();

private:
    TerminalHistoryEntry Record(TerminalHistoryEntry entry);

    ITerminalCommandExecutor& executor_;
    std::size_t max_history_;
    std::size_t max_output_bytes_;
    std::uint64_t next_sequence_{1};
    std::vector<TerminalHistoryEntry> history_;
};

}  // namespace adamz::remote
