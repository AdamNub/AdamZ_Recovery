#pragma once

#include "adamz/diagnostics/posix_rom_diagnostic_importer.h"

#include <string>

namespace adamz::diagnostics {

// Durable, idempotent archive sink for a verified recovery diagnostics
// directory. It preserves the original AZDR envelope and payload. Retention
// coordination is intentionally delegated to the shared archive manager.
class PosixRomDiagnosticArchiveSink final : public IRomDiagnosticImportSink {
public:
    explicit PosixRomDiagnosticArchiveSink(std::string archive_directory);
    bool Commit(const RomDiagnosticRecord& record) override;

private:
    std::string archive_directory_;
};

}  // namespace adamz::diagnostics
