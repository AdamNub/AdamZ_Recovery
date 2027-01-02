#include "adamz/workflows/reboot_manager.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace adamz;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

class FakeExecutor final : public workflows::IRebootExecutor {
public:
    int calls{0};
    workflows::RebootTarget last{workflows::RebootTarget::kSystem};
    bool should_fail{false};

    core::Result<bool> Execute(workflows::RebootTarget target) override {
        ++calls;
        last = target;
        if (should_fail) {
            return core::Result<bool>::Failure(
                {core::ErrorCode::kIoFailure, "simulated reboot failure", "test", false, false});
        }
        return core::Result<bool>::Success(true);
    }
};

}  // namespace

int main() {
    FakeExecutor executor;
    workflows::RebootManager manager(executor);

    const std::vector<std::string> caps = {
        "power.reboot.system",
        "power.reboot.recovery",
        "power.reboot.bootloader",
        "power.off",
    };

    auto options = manager.ListTargets(caps);
    Check(options.size() == 7, "all seven reboot targets listed");
    Check(options[0].supported && options[0].id == "system", "system supported");
    Check(!options[3].supported && options[3].id == "fastboot", "fastboot unsupported");
    Check(!options[5].supported && options[5].id == "edl", "edl unsupported");
    Check(options[6].supported && options[6].id == "poweroff", "poweroff supported");

    // Unsupported target denied before executor.
    Check(!manager.RequestReboot(workflows::RebootTarget::kEdl, caps, true, false).ok(),
          "unsupported target rejected");
    Check(executor.calls == 0, "executor not invoked for unsupported target");

    // Active critical operation blocks reboot.
    auto busy = manager.RequestReboot(workflows::RebootTarget::kRecovery, caps, true, true);
    Check(!busy.ok() && busy.error().code == core::ErrorCode::kResourceBusy,
          "active critical operation blocks reboot");
    Check(executor.calls == 0, "executor not invoked while critical op active");

    // Unconfirmed request rejected.
    auto unconfirmed = manager.RequestReboot(workflows::RebootTarget::kSystem, caps, false, false);
    Check(!unconfirmed.ok() && unconfirmed.error().code == core::ErrorCode::kAuthorizationRequired,
          "unconfirmed reboot rejected");
    Check(executor.calls == 0, "executor not invoked without confirmation");

    // Invalid enum value rejected.
    auto invalid = manager.RequestReboot(static_cast<workflows::RebootTarget>(99),
                                         caps, true, false);
    Check(!invalid.ok() && invalid.error().code == core::ErrorCode::kInvalidArgument,
          "invalid target rejected");

    // Valid confirmed reboot delegates to executor.
    auto ok = manager.RequestReboot(workflows::RebootTarget::kBootloader, caps, true, false);
    Check(ok.ok() && executor.calls == 1 && executor.last == workflows::RebootTarget::kBootloader,
          "valid confirmed reboot succeeds");

    // Executor failure propagates cleanly.
    executor.should_fail = true;
    Check(!manager.RequestReboot(workflows::RebootTarget::kPowerOff, caps, true, false).ok(),
          "executor failure propagates");

    std::cout << "All reboot manager tests passed\n";
    return 0;
}
