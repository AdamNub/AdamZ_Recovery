#pragma once

#include "adamz/diagnostics/rom_diagnostic_record.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <sys/types.h>

namespace adamz::diagnostics {

// The sink must durably commit records and treat record_id as an idempotency
// key. It returns true only after the record is durable or already committed.
class IRomDiagnosticImportSink {
public:
    virtual ~IRomDiagnosticImportSink() = default;
    virtual bool Commit(const RomDiagnosticRecord& record) = 0;
};

struct RomDiagnosticImportResult {
    std::size_t imported{0};
    std::size_t remaining{0};
};

// Reads immutable AZDR files from a caller-supplied, already-mounted trusted
// private directory. It never mounts storage or chooses a device-specific path.
// A source file is removed only after the sink confirms durable commitment.
class PosixRomDiagnosticImporter final {
public:
    static constexpr std::uint64_t kMaxSourceBytes = 2ULL * 1024ULL * 1024ULL;
    static constexpr std::size_t kMaxSourceRecords = 4096;

    PosixRomDiagnosticImporter(std::string directory_path,
                               uid_t expected_owner_uid,
                               IRomDiagnosticImportSink& sink);
    bool ImportAvailable(RomDiagnosticImportResult* result);

private:
    std::string directory_path_;
    uid_t expected_owner_uid_;
    IRomDiagnosticImportSink& sink_;
};

}  // namespace adamz::diagnostics
