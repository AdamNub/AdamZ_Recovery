#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/core/types.h"
#include "adamz/storage/file_engine.h"

namespace adamz::install {

enum class PackageHeaderFormat {
    kUnknown,
    kZipArchive,
    kAdamzSignedBundle,
    kAndroidBootImage,
    kAndroidSparseImage,
};

struct PackageHeaderReport {
    std::string display_name;
    std::uint64_t size_bytes{0};
    PackageHeaderFormat detected_format{PackageHeaderFormat::kUnknown};
    bool header_matches_extension{false};
    bool signature_verified{false};  // Always false at header-inspection stage.
};

const char* PackageHeaderFormatToString(PackageHeaderFormat format) noexcept;

// Pure byte-header sniffing helper for magic-byte identification.
PackageHeaderFormat DetectPackageHeaderFormat(const std::vector<std::uint8_t>& header_bytes);

// Read-only package header inspector over StorageFileEngine.
// Checks file metadata and leading magic bytes only; does NOT extract archives,
// verify cryptographic signatures, or authorize installation.
class PackageHeaderInspector final {
public:
    explicit PackageHeaderInspector(const storage::StorageFileEngine& engine);

    core::Result<PackageHeaderReport> Inspect(const storage::StorageLocation& location,
                                              const std::string& opaque_entry_id) const;

private:
    const storage::StorageFileEngine& engine_;
};

}  // namespace adamz::install
