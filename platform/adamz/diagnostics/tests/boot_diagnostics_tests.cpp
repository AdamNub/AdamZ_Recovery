#include <cassert>
#include <string>
#include <stdexcept>
#include <vector>

#include "adamz/diagnostics/boot_diagnostics.h"

namespace {
class Clock final : public adamz::diagnostics::IBootDiagnosticsClock {
public:
    std::uint64_t NowUnixSeconds() const override { return now; }
    std::uint64_t now{1700000000};
};

class Store final : public adamz::diagnostics::IBootDiagnosticsStore {
public:
    bool Append(const adamz::diagnostics::BootDiagnosticEvent& event) override {
        if (throw_on_append) throw std::runtime_error("fixture append exception");
        if (fail) return false;
        events.push_back(event);
        return true;
    }
    bool fail{false};
    bool throw_on_append{false};
    std::vector<adamz::diagnostics::BootDiagnosticEvent> events;
};
}  // namespace

int main() {
    using namespace adamz::diagnostics;
    Clock clock;
    Store store;
    BootDiagnosticsRecorder recorder(store, clock);

    assert(!recorder.active());
    assert(!recorder.Record(DiagnosticSeverity::kError,
                            DiagnosticSource::kKernel, "KERNEL_PANIC",
                            "panic before session"));
    assert(!recorder.BeginSession(""));
    assert(!recorder.BeginSession(std::string(97, 'x')));
    assert(recorder.BeginSession("boot-0001"));
    assert(recorder.active());

    assert(recorder.Record(DiagnosticSeverity::kCritical,
                           DiagnosticSource::kPstore, "PSTORE_CAPTURED",
                           "Previous boot failure snapshot captured"));
    assert(store.events.size() == 1);
    assert(store.events[0].sequence == 1);
    assert(store.events[0].boot_session_id == "boot-0001");
    assert(store.events[0].timestamp_unix_seconds == clock.now);

    assert(!recorder.Record(DiagnosticSeverity::kError,
                            DiagnosticSource::kInit, "BAD\nCODE", "bad"));
    assert(!recorder.Record(DiagnosticSeverity::kError,
                            DiagnosticSource::kInit, "INIT_FAILED",
                            std::string(513, 'x')));

    store.fail = true;
    assert(!recorder.Record(DiagnosticSeverity::kError,
                            DiagnosticSource::kMount, "MOUNT_FAILED",
                            "persistent store unavailable"));
    store.fail = false;
    assert(!recorder.active());
    assert(!recorder.Record(DiagnosticSeverity::kWarning,
                            DiagnosticSource::kMount, "MOUNT_RETRY",
                            "must remain paused"));
    assert(store.events.size() == 1);

    // Exceptions at the store boundary also pause this session.
    assert(recorder.BeginSession("boot-throw"));
    store.throw_on_append = true;
    assert(!recorder.Record(DiagnosticSeverity::kError, DiagnosticSource::kOther,
                            "STORE_THROW", "fixture throws"));
    assert(!recorder.active());
    store.throw_on_append = false;

    // A new boot/session can resume capture after the storage condition has
    // been repaired; the failed append did not consume a sequence number.
    assert(recorder.BeginSession("boot-0002"));
    assert(recorder.Record(DiagnosticSeverity::kInfo,
                           DiagnosticSource::kRecoveryStartup, "RECOVERY_START",
                           "Recovery startup"));
    assert(store.events.back().sequence == 1);
    assert(store.events.back().boot_session_id == "boot-0002");
    return 0;
}
