#pragma once

#include "adamz/diagnostics/posix_rom_diagnostic_importer.h"

#include <string>
#include <sys/types.h>

namespace adamz::diagnostics {

// Durable, idempotent archive sink for a verified recovery diagnostics
// directory. It preserves the original AZDR envelope and payload. Retention
// coordination is intentionally delegated to the shared archive manager.
class PosixRomDiagnosticArchiveSink final : public IRomDiagnosticImportSink {
public:
    explicit PosixRomDiagnosticArchiveSink(
        std::string archive_directory,
        std::string rom_spool_directory = {},
        uid_t rom_spool_owner_uid = 0);
    bool Commit(const RomDiagnosticRecord& record) override;

private:
    std::string archive_directory_;
    std::string rom_spool_directory_;
    uid_t rom_spool_owner_uid_{0};
};

}  // namespace adamz::diagnostics
