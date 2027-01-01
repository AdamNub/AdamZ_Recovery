#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/core/types.h"
#include "adamz/storage/file_engine.h"

namespace adamz::install {

enum class PackageKind {
    kFlashableZip,
    kAdamzPackage,
    kRawImage,
    kUnknown,
};

struct DiscoveredPackage {
    storage::StorageLocation location;
    std::string opaque_entry_id;
    std::string display_name;
    std::uint64_t size_bytes{0};
    PackageKind kind{PackageKind::kUnknown};
    bool within_size_limit{false};
};

struct PackageDiscoveryOptions {
    std::uint64_t max_package_bytes{8ULL * 1024ULL * 1024ULL * 1024ULL};  // 8 GiB default cap.
    bool include_raw_images{true};
    bool include_oversized{false};
};

PackageKind ClassifyPackageFilename(const std::string& display_name);
const char* PackageKindToString(PackageKind kind) noexcept;

// Read-only package discovery facade built over StorageFileEngine.
// Lists candidate flashable artifacts without reading package contents,
// verifying signatures, or authorizing installation.
class PackageCatalogService final {
public:
    explicit PackageCatalogService(const storage::StorageFileEngine& engine);

    core::Result<std::vector<DiscoveredPackage>> Discover(
        const storage::StorageLocation& location,
        const std::string& page_token = {},
        const PackageDiscoveryOptions& options = {}) const;

private:
    const storage::StorageFileEngine& engine_;
};

}  // namespace adamz::install
