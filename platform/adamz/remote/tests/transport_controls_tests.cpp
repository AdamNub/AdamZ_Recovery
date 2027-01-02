#include "adamz/remote/transport_controls.h"

#include <cstdlib>
#include <iostream>

using namespace adamz;
using namespace adamz::remote;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

class FakeAdb final : public IAdbSideloadBackend {
public:
    int starts{0};
    int cancels{0};
    core::Result<bool> StartListener(std::uint64_t) override {
        ++starts;
        return core::Result<bool>::Success(true);
    }
    core::Result<bool> Cancel() override {
        ++cancels;
        return core::Result<bool>::Success(true);
    }
};

class FakeMtp final : public IMtpBackend {
public:
    int enables{0};
    int disables{0};
    MtpAccessMode last_mode{MtpAccessMode::kDisabled};
    core::Result<bool> Enable(const std::string&, MtpAccessMode mode) override {
        ++enables;
        last_mode = mode;
        return core::Result<bool>::Success(true);
    }
    core::Result<bool> Disable() override {
        ++disables;
        return core::Result<bool>::Success(true);
    }
};

}  // namespace

int main() {
    // ADB sideload.
    FakeAdb adb_backend;
    AdbSideloadController adb(adb_backend, 1024);
    Check(!adb.Start(false, true).ok(), "unsupported adb denied");
    Check(!adb.Start(true, false).ok(), "unconfirmed adb denied");
    Check(adb.Start(true, true).ok() && adb.Status().state == AdbSideloadState::kAwaitingHost,
          "adb starts awaiting host");
    Check(!adb.Start(true, true).ok(), "duplicate active adb denied");
    Check(!adb.ReportProgress(2048).ok(), "oversized sideload progress rejected");
    Check(adb.ReportProgress(512).ok() && adb.Status().state == AdbSideloadState::kReceiving,
          "valid progress accepted");
    Check(!adb.ReportProgress(256).ok(), "regressing progress rejected");
    Check(!adb.Complete(true, "premature").ok(), "successful completion before verification rejected");
    Check(adb.MarkVerifying().ok() && adb.Complete(true, "verified").ok(), "complete succeeds");
    Check(adb.Status().state == AdbSideloadState::kCompleted, "final state completed");
    Check(adb.Start(true, true).ok() && adb.Cancel().ok() && adb_backend.cancels == 1,
          "cancel works on active session");

    // MTP.
    FakeMtp mtp_backend;
    MtpSessionController mtp(mtp_backend);
    Check(!mtp.Enable("userdata", MtpAccessMode::kReadOnly, false, true, true).ok(),
          "unsupported mtp denied");
    Check(!mtp.Enable("userdata", MtpAccessMode::kReadOnly, true, false, false).ok(),
          "unconfirmed mtp denied");
    Check(!mtp.Enable("userdata", MtpAccessMode::kReadWrite, true, false, true).ok(),
          "rw mtp on read-only mount denied");
    Check(!mtp.Enable("../bad", MtpAccessMode::kReadOnly, true, false, true).ok(),
          "unsafe location rejected");
    Check(!mtp.Enable("userdata", static_cast<MtpAccessMode>(99), true, true, true).ok(),
          "unknown MTP access mode rejected");
    Check(mtp.Enable("userdata", MtpAccessMode::kReadOnly, true, false, true).ok() &&
              mtp.Status().active && mtp.Status().mode == MtpAccessMode::kReadOnly,
          "read-only mtp enabled");
    Check(!mtp.Enable("other", MtpAccessMode::kReadOnly, true, false, true).ok(),
          "second MTP session rejected while first is active");
    Check(mtp.Disable().ok() && !mtp.Status().active && mtp_backend.disables == 1,
          "mtp disabled");

    // Terminal policy.
    RecoveryTerminalPolicy terminal;
    auto uname = terminal.Evaluate("uname -a", TerminalPermission::kReadOnly);
    Check(uname.allowed && uname.argv.size() == 2 && uname.argv[0] == "uname",
          "fixed read-only uname form allowed");
    Check(!terminal.Evaluate("ls -la /sdcard", TerminalPermission::kReadOnly).allowed,
          "arbitrary path inspection remains disabled");
    auto invalid_permission = terminal.Evaluate("uname -a", static_cast<TerminalPermission>(99));
    Check(!invalid_permission.allowed, "unknown terminal permission denied");
    auto chained = terminal.Evaluate("ls; rm -rf /", TerminalPermission::kElevated);
    Check(!chained.allowed, "shell chaining rejected even when elevated");
    auto pipe = terminal.Evaluate("cat a | grep b", TerminalPermission::kElevated);
    Check(!pipe.allowed, "pipe rejected");
    auto subst = terminal.Evaluate("cat $(id)", TerminalPermission::kElevated);
    Check(!subst.allowed, "command substitution rejected");
    auto mount_ro = terminal.Evaluate("mount /system", TerminalPermission::kReadOnly);
    Check(!mount_ro.allowed, "mount denied for read-only permission");
    auto mount_el = terminal.Evaluate("mount /system", TerminalPermission::kElevated);
    Check(!mount_el.allowed, "unstructured mount remains disabled even with elevated permission");
    auto unknown = terminal.Evaluate("rm -rf /data", TerminalPermission::kElevated);
    Check(!unknown.allowed, "destructive unallowlisted command denied");

    std::cout << "All transport controls tests passed\n";
    return 0;
}
