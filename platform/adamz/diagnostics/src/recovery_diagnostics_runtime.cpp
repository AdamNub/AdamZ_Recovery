#include "adamz/diagnostics/recovery_diagnostics_runtime.h"
#include "adamz/diagnostics/recovery_diagnostics_lifecycle.h"
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
namespace adamz::diagnostics {
namespace {
std::string ResolveBootSessionId(std::string requested) {
    if (!requested.empty()) return requested;
    const int fd = open("/proc/sys/kernel/random/boot_id", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return {};
    char value[64]{};
    std::size_t used = 0;
    while (used < sizeof(value) - 1) {
        const ssize_t count = read(fd, value + used, sizeof(value) - 1 - used);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        used += static_cast<std::size_t>(count);
    }
    close(fd);
    while (used > 0 && (value[used - 1] == '\n' || value[used - 1] == '\r')) --used;
    if (used != 36) return {};
    for (std::size_t i = 0; i < used; ++i) {
        const char c = value[i];
        const bool hyphen = i == 8 || i == 13 || i == 18 || i == 23;
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if ((hyphen && c != '-') || (!hyphen && !hex)) return {};
    }
    return std::string("linux-") + std::string(value, used);
}
}
RecoveryDiagnosticsRuntime::RecoveryDiagnosticsRuntime(
        std::string persistent_directory, std::string pstore_directory,
        const IBootDiagnosticsClock& clock, std::string boot_session_id,
        std::string rom_spool_directory, uid_t rom_spool_owner_uid)
    : store_(persistent_directory), recorder_(store_, clock),
      pstore_collector_(std::move(pstore_directory), persistent_directory,
                        rom_spool_directory, rom_spool_owner_uid),
      startup_(store_, recorder_, pstore_collector_, ResolveBootSessionId(std::move(boot_session_id))),
      clock_(clock), persistent_directory_(persistent_directory),
      rom_spool_directory_(rom_spool_directory), rom_spool_owner_uid_(rom_spool_owner_uid) {
    if (!rom_spool_directory.empty()) {
        rom_sink_ = std::make_unique<PosixRomDiagnosticArchiveSink>(
            persistent_directory, rom_spool_directory, rom_spool_owner_uid);
        rom_importer_ = std::make_unique<PosixRomDiagnosticImporter>(
            std::move(rom_spool_directory), rom_spool_owner_uid, *rom_sink_);
        startup_.SetRomImporter(rom_importer_.get());
    }
}
RecoveryDiagnosticsRuntime::~RecoveryDiagnosticsRuntime() { UnregisterTwrpStartupHook(); }
bool RecoveryDiagnosticsRuntime::RegisterTwrpStartupHook() {
    if (registered_) return true;
    registered_ = adamz_diagnostics_register_recovery_startup(this, &RecoveryDiagnosticsRuntime::StartThunk) == 1;
    return registered_;
}
void RecoveryDiagnosticsRuntime::UnregisterTwrpStartupHook() {
    if (!registered_) return;
    adamz_diagnostics_unregister_recovery_startup(this);
    registered_ = false;
}
int RecoveryDiagnosticsRuntime::StartThunk(void* context) {
    if (context == nullptr) return ADAMZ_DIAGNOSTICS_LIFECYCLE_FAILED;
    return static_cast<RecoveryDiagnosticsRuntime*>(context)->Start();
}
int RecoveryDiagnosticsRuntime::Start() {
    if (started_) return report_.store_ready && report_.session_started
        ? ADAMZ_DIAGNOSTICS_LIFECYCLE_READY : ADAMZ_DIAGNOSTICS_LIFECYCLE_FAILED;
    report_ = startup_.Start(clock_.NowUnixSeconds());
    started_ = report_.store_ready && report_.session_started;
    if (started_ && !rom_spool_directory_.empty()) {
        report_.global_retention_attempted = true;
        report_.global_retention_succeeded = PosixDiagnosticsRetentionManager::EnforceGlobal(
            persistent_directory_, rom_spool_directory_, rom_spool_owner_uid_);
    }
    return started_ ? ADAMZ_DIAGNOSTICS_LIFECYCLE_READY : ADAMZ_DIAGNOSTICS_LIFECYCLE_FAILED;
}
}  // namespace adamz::diagnostics
