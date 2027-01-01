#pragma once
#include "adamz/diagnostics/boot_diagnostics.h"
#include "adamz/diagnostics/posix_boot_diagnostics_store.h"
#include "adamz/diagnostics/posix_pstore_collector.h"
#include "adamz/diagnostics/posix_rom_diagnostic_importer.h"
#include <cstdint>
#include <string>
#include <utility>
namespace adamz::diagnostics {
struct RecoveryDiagnosticsStartupReport {
    bool store_ready{false};
    bool session_started{false};
    bool startup_event_recorded{false};
    bool rom_import_attempted{false};
    bool rom_import_succeeded{false};
    bool global_retention_attempted{false};
    bool global_retention_succeeded{false};
    std::size_t rom_records_imported{0};
    std::size_t rom_records_remaining{0};
    PstoreCaptureReport pstore;
};
class RecoveryDiagnosticsStartup final {
public:
    RecoveryDiagnosticsStartup(PosixBootDiagnosticsStore& store,
                               BootDiagnosticsRecorder& recorder,
                               const PosixPstoreCollector& pstore_collector,
                               std::string boot_session_id)
        : store_(store), recorder_(recorder), pstore_collector_(pstore_collector),
          boot_session_id_(std::move(boot_session_id)) {}
    void SetRomImporter(PosixRomDiagnosticImporter* importer) { rom_importer_ = importer; }
    RecoveryDiagnosticsStartupReport Start(std::uint64_t timestamp_unix_seconds);
private:
    PosixBootDiagnosticsStore& store_;
    BootDiagnosticsRecorder& recorder_;
    const PosixPstoreCollector& pstore_collector_;
    std::string boot_session_id_;
    PosixRomDiagnosticImporter* rom_importer_{nullptr};
};
}  // namespace adamz::diagnostics
