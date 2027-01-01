#include "adamz/remote/terminal_session.h"

#include <algorithm>
#include <utility>

namespace adamz::remote {

RecoveryTerminalSession::RecoveryTerminalSession(ITerminalCommandExecutor& executor,
                                                 std::size_t max_history,
                                                 std::size_t max_output_bytes)
    : executor_(executor),
      max_history_(std::clamp<std::size_t>(max_history, 1, kMaxTerminalHistory)),
      max_output_bytes_(std::clamp<std::size_t>(max_output_bytes, 64, kMaxTerminalOutputBytes)) {}

TerminalHistoryEntry RecoveryTerminalSession::Record(TerminalHistoryEntry entry) {
    entry.sequence = next_sequence_++;
    if (history_.size() >= max_history_) {
        history_.erase(history_.begin(),
                       history_.begin() + static_cast<std::ptrdiff_t>(
                                              history_.size() - max_history_ + 1));
    }
    history_.push_back(entry);
    return entry;
}

TerminalHistoryEntry RecoveryTerminalSession::Run(const std::string& command_line,
                                                  TerminalPermission permission,
                                                  std::uint64_t timestamp_unix_seconds) {
    TerminalHistoryEntry entry;
    entry.timestamp_unix_seconds = timestamp_unix_seconds;
    entry.command_line = command_line.substr(0, std::min<std::size_t>(command_line.size(), 256));
    entry.permission = permission;

    RecoveryTerminalPolicy policy;
    auto decision = policy.Evaluate(command_line, permission);
    if (!decision.allowed) {
        entry.allowed = false;
        entry.exit_code = -1;
        entry.output = decision.reason;
        return Record(std::move(entry));
    }

    const std::string& cmd = decision.argv.front();
    if (cmd == "clear") {
        ClearHistory();
        entry.allowed = true;
        entry.exit_code = 0;
        entry.output = "";
        entry.sequence = next_sequence_++;
        return entry;
    }
    if (cmd == "help") {
        entry.allowed = true;
        entry.exit_code = 0;
        entry.output = "Read-only: uname date id pwd free uptime help clear";
        return Record(std::move(entry));
    }

    auto exec_res = executor_.Execute(decision.argv);
    entry.allowed = true;
    if (!exec_res.ok()) {
        entry.exit_code = -1;
        const std::string& error_message = exec_res.error().message;
        entry.output = error_message.substr(0, max_output_bytes_);
        entry.output_truncated = error_message.size() > max_output_bytes_;
        return Record(std::move(entry));
    }

    entry.exit_code = exec_res.value().exit_code;
    const std::string& raw_out = exec_res.value().output;
    if (raw_out.size() > max_output_bytes_) {
        entry.output = raw_out.substr(0, max_output_bytes_);
        entry.output_truncated = true;
    } else {
        entry.output = raw_out;
    }
    return Record(std::move(entry));
}

void RecoveryTerminalSession::ClearHistory() {
    history_.clear();
}

}  // namespace adamz::remote
