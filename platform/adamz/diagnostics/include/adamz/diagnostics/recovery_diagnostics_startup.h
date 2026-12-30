#pragma once

#include "adamz/diagnostics/boot_diagnostics.h"
#include "adamz/diagnostics/posix_boot_diagnostics_store.h"
#include "adamz/diagnostics/posix_pstore_collector.h"

#include <cstdint>
#include <string>
#include <utility>

namespace adamz::diagnostics {

struct RecoveryDiagnosticsStartupReport {
    bool store_ready{false};
    bool session_started{false};
    bool startup_event_recorded{false};
    PstoreCaptureReport pstore;
};

// Device runtime calls Start after mounting and verifying the private
// diagnostics destination, and before any component clears or rotates pstore.
// This service intentionally never mounts partitions or blocks recovery boot
// when diagnostics storage is unavailable.
class RecoveryDiagnosticsStartup final {
public:
    RecoveryDiagnosticsStartup(PosixBootDiagnosticsStore& store,
                               BootDiagnosticsRecorder& recorder,
                               const PosixPstoreCollector& pstore_collector,
                               std::string boot_session_id)
        : store_(store), recorder_(recorder),
          pstore_collector_(pstore_collector),
          boot_session_id_(std::move(boot_session_id)) {}

    RecoveryDiagnosticsStartupReport Start(std::uint64_t timestamp_unix_seconds);

private:
    PosixBootDiagnosticsStore& store_;
    BootDiagnosticsRecorder& recorder_;
    const PosixPstoreCollector& pstore_collector_;
    std::string boot_session_id_;
};

}  // namespace adamz::diagnostics
