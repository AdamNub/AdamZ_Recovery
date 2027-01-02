#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <sys/types.h>

namespace adamz::diagnostics {

struct PstoreCaptureReport {
    std::size_t files_seen{0};
    std::size_t files_preserved{0};
    std::size_t files_skipped{0};
    std::size_t files_truncated{0};
    std::uint64_t bytes_preserved{0};
    bool source_available{false};
    bool destination_available{false};
};

// Copies known Linux pstore/ramoops records into a caller-provided,
// already-mounted private diagnostics directory. Source records are never
// removed. Both directories must be trusted and writable/readable as needed.
class PosixPstoreCollector final {
public:
    explicit PosixPstoreCollector(std::string pstore_directory,
                                  std::string archive_directory,
                                  std::string rom_spool_directory = {},
                                  uid_t rom_spool_owner_uid = 0);
    PstoreCaptureReport Capture(std::uint64_t capture_timestamp) const;

private:
    std::string pstore_directory_;
    std::string archive_directory_;
    std::string rom_spool_directory_;
    uid_t rom_spool_owner_uid_{0};
};

}  // namespace adamz::diagnostics
