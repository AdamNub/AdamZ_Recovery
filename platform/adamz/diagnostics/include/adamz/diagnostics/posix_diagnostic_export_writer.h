#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <sys/types.h>
#include <unistd.h>

namespace adamz::diagnostics {

// Controlled export publication. The caller supplies an already-mounted,
// owner-private destination directory chosen by a trusted UI after explicit
// user authorization. Exports are owner-only JSON files published atomically
// without overwriting an existing file; this class never uploads or transmits
// data, and the UI may hand the resulting path to the platform share sheet.
class PosixDiagnosticExportWriter final {
public:
    static constexpr std::uint64_t kMaxExportBytes = 256ULL * 1024ULL;
    explicit PosixDiagnosticExportWriter(std::string directory_path,
                                         uid_t expected_owner_uid = geteuid());

    bool WriteJson(const std::string& filename, const std::string& json,
                   bool user_confirmed);

private:
    std::string directory_path_;
    uid_t expected_owner_uid_;
};

}  // namespace adamz::diagnostics
