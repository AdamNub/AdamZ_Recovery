#include "adamz/install/package_catalog.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace adamz::install {
namespace {

std::string ToLowerAscii(const std::string& input) {
    std::string out = input;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool EndsWith(const std::string& value, const std::string& suffix) {
    return value.size() > suffix.size() &&
           value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

}  // namespace

PackageKind ClassifyPackageFilename(const std::string& display_name) {
    const std::string lower = ToLowerAscii(display_name);
    if (EndsWith(lower, ".zip")) return PackageKind::kFlashableZip;
    if (EndsWith(lower, ".azp")) return PackageKind::kAdamzPackage;
    if (EndsWith(lower, ".img")) return PackageKind::kRawImage;
    return PackageKind::kUnknown;
}

const char* PackageKindToString(PackageKind kind) noexcept {
    switch (kind) {
        case PackageKind::kFlashableZip: return "flashable_zip";
        case PackageKind::kAdamzPackage: return "adamz_package";
        case PackageKind::kRawImage: return "raw_image";
        case PackageKind::kUnknown: return "unknown";
    }
    return "unknown";
}

PackageCatalogService::PackageCatalogService(const storage::StorageFileEngine& engine)
    : engine_(engine) {}

core::Result<std::vector<DiscoveredPackage>> PackageCatalogService::Discover(
    const storage::StorageLocation& location,
    const std::string& page_token,
    const PackageDiscoveryOptions& options) const {
    if (options.max_package_bytes == 0) {
        return core::Result<std::vector<DiscoveredPackage>>::Failure(
            {core::ErrorCode::kInvalidArgument, "Package size limit must be nonzero",
             "package-catalog", false, false});
    }

    auto page = engine_.ListPage(location, page_token);
    if (!page.ok()) {
        return core::Result<std::vector<DiscoveredPackage>>::Failure(page.error());
    }

    std::vector<DiscoveredPackage> results;
    for (const auto& entry : page.value().entries) {
        if (entry.directory || !entry.readable || entry.size_bytes == 0) continue;
        const PackageKind kind = ClassifyPackageFilename(entry.display_name);
        if (kind == PackageKind::kUnknown) continue;
        if (kind == PackageKind::kRawImage && !options.include_raw_images) continue;

        const bool within_limit = entry.size_bytes <= options.max_package_bytes;
        if (!within_limit && !options.include_oversized) continue;

        results.push_back({
            location,
            entry.opaque_entry_id,
            entry.display_name,
            entry.size_bytes,
            kind,
            within_limit,
        });
    }

    std::sort(results.begin(), results.end(),
              [](const DiscoveredPackage& a, const DiscoveredPackage& b) {
                  return ToLowerAscii(a.display_name) < ToLowerAscii(b.display_name);
              });
    return core::Result<std::vector<DiscoveredPackage>>::Success(std::move(results));
}

}  // namespace adamz::install
