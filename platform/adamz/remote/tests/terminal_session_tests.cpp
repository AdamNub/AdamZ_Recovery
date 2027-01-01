#include "adamz/remote/terminal_session.h"

#include <cstdlib>
#include <iostream>
#include <string>

using namespace adamz;
using namespace adamz::remote;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

class FakeExec final : public ITerminalCommandExecutor {
public:
    int calls{0};
    std::vector<std::string> last_argv;
    std::string reply{"ok"};
    int exit_code{0};

    core::Result<TerminalExecResult> Execute(const std::vector<std::string>& argv) override {
        ++calls;
        last_argv = argv;
        return core::Result<TerminalExecResult>::Success({exit_code, reply});
    }
};

}  // namespace

int main() {
    FakeExec exec;
    RecoveryTerminalSession session(exec, 3, 64);

    // Denied command never calls executor and is recorded for auditing.
    auto denied = session.Run("ls; rm -rf /", TerminalPermission::kElevated, 10);
    Check(!denied.allowed && denied.exit_code == -1 && exec.calls == 0,
          "denied command blocked before executor");

    // Built-in help works without invoking executor.
    auto help = session.Run("help", TerminalPermission::kReadOnly, 11);
    Check(help.allowed && help.exit_code == 0 && exec.calls == 0,
          "built-in help runs locally");
    Check(help.output.find("ls") == std::string::npos &&
              help.output.find("uname") != std::string::npos,
          "help lists only commands allowed by the terminal policy");

    // Oversized output truncated cleanly.
    exec.reply = std::string(200, 'x');
    auto ls = session.Run("uname -a", TerminalPermission::kReadOnly, 12);
    Check(ls.allowed && ls.exit_code == 0 && exec.calls == 1 &&
              ls.output_truncated && ls.output.size() == 64,
          "allowed command executed with bounded output");

    // Elevated command denied for read-only permission.
    auto mount_denied = session.Run("mount /system", TerminalPermission::kReadOnly, 13);
    Check(!mount_denied.allowed && exec.calls == 1, "elevated command denied when read-only");
    auto mount_elevated = session.Run("mount /system", TerminalPermission::kElevated, 15);
    Check(!mount_elevated.allowed && exec.calls == 1,
          "unstructured elevated command remains disabled even with elevated permission");
    Check(session.History().size() == 3, "history bounded to max 3 entries");
    Check(session.History().front().sequence == 2, "oldest entry dropped first");

    // Built-in clear wipes history without executor.
    auto cleared = session.Run("clear", TerminalPermission::kReadOnly, 14);
    Check(cleared.allowed && session.History().empty() && exec.calls == 1,
          "clear resets history locally");

    std::cout << "All terminal session tests passed\n";
    return 0;
}
