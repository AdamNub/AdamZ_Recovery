#include "adamz/remote/transport_controls.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <iterator>
#include <utility>

namespace adamz::remote {
namespace {

constexpr std::size_t kMaxCommandLength = 256;
constexpr std::size_t kMaxArgvCount = 16;
constexpr std::uint64_t kMaxSideloadBytes = 8ULL * 1024ULL * 1024ULL * 1024ULL;
constexpr std::size_t kMaxStatusDetailBytes = 256;

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "transport-controls", false, false};
}

bool ContainsForbiddenShellChars(const std::string& line) {
    for (unsigned char c : line) {
        if (c < 0x20 || c == 0x7f) return true;
        switch (c) {
            case ';':
            case '|':
            case '&':
            case '`':
            case '$':
            case '>':
            case '<':
            case '(':
            case ')':
            case '{':
            case '}':
            case '\\':
            case '\'':
            case '"':
                return true;
            default:
                break;
        }
    }
    return false;
}

bool IsSafeLocationId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    });
}

std::vector<std::string> SplitWhitespace(const std::string& input) {
    std::istringstream in(input);
    std::vector<std::string> tokens;
    std::string tok;
    while (in >> tok) {
        tokens.push_back(std::move(tok));
    }
    return tokens;
}

bool IsReadOnlyCommand(const std::string& cmd) {
    // Only fixed, argument-free inspection commands are enabled. Commands
    // accepting arbitrary paths or options can disclose private data or alter
    // their behavior in surprising ways and stay disabled until they have a
    // command-specific argument schema.
    static const char* kReadOnly[] = {
        "uname", "date", "id", "pwd", "free", "uptime", "help", "clear",
    };
    return std::find(std::begin(kReadOnly), std::end(kReadOnly), cmd) != std::end(kReadOnly);
}

bool IsElevatedCommand(const std::string& /*cmd*/) {
    // No elevated shell command is safe with the current free-form argv
    // interface. Mutations must go through typed, confirmation-bound services.
    return false;
}

}  // namespace

// --- AdbSideloadController ---

AdbSideloadController::AdbSideloadController(IAdbSideloadBackend& backend,
                                             std::uint64_t max_package_bytes)
    : backend_(backend), max_package_bytes_(std::min<std::uint64_t>(max_package_bytes, kMaxSideloadBytes)) {
    status_.max_bytes = max_package_bytes_;
}

core::Result<bool> AdbSideloadController::Start(bool capability_supported,
                                                bool user_confirmed) {
    if (max_package_bytes_ == 0) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "ADB sideload size limit must be nonzero"));
    }
    if (!capability_supported) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kUnsupportedCapability, "ADB sideload is unsupported"));
    }
    if (!user_confirmed) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "User confirmation required to start ADB sideload"));
    }
    if (status_.state == AdbSideloadState::kAwaitingHost ||
        status_.state == AdbSideloadState::kReceiving ||
        status_.state == AdbSideloadState::kVerifying) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kResourceBusy, "ADB sideload session already active"));
    }
    auto started = backend_.StartListener(max_package_bytes_);
    if (!started.ok()) return started;

    status_.state = AdbSideloadState::kAwaitingHost;
    status_.bytes_received = 0;
    status_.max_bytes = max_package_bytes_;
    status_.detail = "waiting_for_host";
    return core::Result<bool>::Success(true);
}

core::Result<bool> AdbSideloadController::ReportProgress(std::uint64_t bytes_received) {
    if (status_.state != AdbSideloadState::kAwaitingHost &&
        status_.state != AdbSideloadState::kReceiving) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidStateTransition, "No active sideload transfer"));
    }
    if (bytes_received > max_package_bytes_ || bytes_received < status_.bytes_received) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid sideload byte progress"));
    }
    status_.state = AdbSideloadState::kReceiving;
    status_.bytes_received = bytes_received;
    status_.detail = "receiving";
    return core::Result<bool>::Success(true);
}

core::Result<bool> AdbSideloadController::MarkVerifying() {
    if (status_.state != AdbSideloadState::kReceiving) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidStateTransition,
                      "Cannot verify before receiving data"));
    }
    status_.state = AdbSideloadState::kVerifying;
    status_.detail = "verifying";
    return core::Result<bool>::Success(true);
}

core::Result<bool> AdbSideloadController::Complete(bool success, const std::string& detail) {
    if (status_.state != AdbSideloadState::kVerifying &&
        status_.state != AdbSideloadState::kReceiving) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidStateTransition, "Sideload is not active"));
    }
    if (success && status_.state != AdbSideloadState::kVerifying) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidStateTransition,
                      "Successful sideload completion requires verification"));
    }
    status_.state = success ? AdbSideloadState::kCompleted : AdbSideloadState::kFailed;
    status_.detail = detail.substr(0, kMaxStatusDetailBytes);
    return core::Result<bool>::Success(true);
}

core::Result<bool> AdbSideloadController::Cancel() {
    if (status_.state != AdbSideloadState::kAwaitingHost &&
        status_.state != AdbSideloadState::kReceiving &&
        status_.state != AdbSideloadState::kVerifying) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidStateTransition, "No active sideload to cancel"));
    }
    auto cancelled = backend_.Cancel();
    if (!cancelled.ok()) return cancelled;
    status_.state = AdbSideloadState::kCancelled;
    status_.detail = "cancelled";
    return core::Result<bool>::Success(true);
}

// --- MtpSessionController ---

MtpSessionController::MtpSessionController(IMtpBackend& backend) : backend_(backend) {}

core::Result<bool> MtpSessionController::Enable(const std::string& location_id,
                                                MtpAccessMode mode,
                                                bool capability_supported,
                                                bool location_writable,
                                                bool user_confirmed) {
    if (!capability_supported) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kUnsupportedCapability, "MTP is not supported"));
    }
    if ((mode != MtpAccessMode::kReadOnly && mode != MtpAccessMode::kReadWrite) ||
        !IsSafeLocationId(location_id)) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Invalid MTP mode or location ID"));
    }
    if (!user_confirmed) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "User confirmation required to enable MTP"));
    }
    if (mode == MtpAccessMode::kReadWrite && !location_writable) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kPreconditionFailed,
                      "Read-write MTP requires a writable mounted volume"));
    }
    if (status_.active) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kResourceBusy, "An MTP session is already active"));
    }
    auto enabled = backend_.Enable(location_id, mode);
    if (!enabled.ok()) return enabled;

    status_ = {true, mode, location_id};
    return core::Result<bool>::Success(true);
}

core::Result<bool> MtpSessionController::Disable() {
    if (!status_.active) return core::Result<bool>::Success(true);
    auto disabled = backend_.Disable();
    if (!disabled.ok()) return disabled;
    status_ = {};
    return core::Result<bool>::Success(true);
}

// --- RecoveryTerminalPolicy ---

TerminalDecision RecoveryTerminalPolicy::Evaluate(const std::string& command_line,
                                                  TerminalPermission permission) const {
    if (permission != TerminalPermission::kReadOnly &&
        permission != TerminalPermission::kElevated) {
        return {false, false, {}, "invalid terminal permission"};
    }
    if (command_line.empty() || command_line.size() > kMaxCommandLength) {
        return {false, false, {}, "command empty or too long"};
    }
    if (ContainsForbiddenShellChars(command_line)) {
        return {false, false, {}, "shell metacharacters or control characters forbidden"};
    }
    auto argv = SplitWhitespace(command_line);
    if (argv.empty() || argv.size() > kMaxArgvCount) {
        return {false, false, {}, "invalid argument count"};
    }
    const std::string& cmd = argv.front();
    if (IsReadOnlyCommand(cmd)) {
        const bool valid_args = argv.size() == 1 ||
                                (cmd == "uname" && argv.size() == 2 && argv[1] == "-a");
        if (!valid_args) return {false, false, {}, "arguments are not permitted for this command"};
        return {true, false, std::move(argv), "allowed read-only command"};
    }
    if (IsElevatedCommand(cmd)) {
        if (permission != TerminalPermission::kElevated) {
            return {false, true, {}, "elevated permission required"};
        }
        return {true, true, std::move(argv), "allowed elevated command"};
    }
    return {false, false, {}, "command not in recovery allowlist"};
}

}  // namespace adamz::remote
