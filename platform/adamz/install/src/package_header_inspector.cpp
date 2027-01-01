#include "adamz/install/package_header_inspector.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace adamz::install {
namespace {

constexpr std::uint32_t kHeaderReadBytes = 16;

std::string ToLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

bool EndsWith(const std::string& value, const std::string& suffix) {
    return value.size() > suffix.size() &&
           value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool StartsWithBytes(const std::vector<std::uint8_t>& data,
                     const std::uint8_t* magic,
                     std::size_t len) {
    if (data.size() < len) return false;
    return std::equal(magic, magic + len, data.begin());
}

bool FormatMatchesFilename(PackageHeaderFormat format, const std::string& display_name) {
    const std::string lower = ToLowerAscii(display_name);
    switch (format) {
        case PackageHeaderFormat::kZipArchive:
            return EndsWith(lower, ".zip");
        case PackageHeaderFormat::kAdamzSignedBundle:
            return EndsWith(lower, ".azp");
        case PackageHeaderFormat::kAndroidBootImage:
        case PackageHeaderFormat::kAndroidSparseImage:
            return EndsWith(lower, ".img");
        case PackageHeaderFormat::kUnknown:
            return false;
    }
    return false;
}

}  // namespace

const char* PackageHeaderFormatToString(PackageHeaderFormat format) noexcept {
    switch (format) {
        case PackageHeaderFormat::kUnknown: return "unknown";
        case PackageHeaderFormat::kZipArchive: return "zip_archive";
        case PackageHeaderFormat::kAdamzSignedBundle: return "adamz_signed_bundle";
        case PackageHeaderFormat::kAndroidBootImage: return "android_boot_image";
        case PackageHeaderFormat::kAndroidSparseImage: return "android_sparse_image";
    }
    return "unknown";
}

PackageHeaderFormat DetectPackageHeaderFormat(const std::vector<std::uint8_t>& header_bytes) {
    static constexpr std::uint8_t kZipLocal[] = {'P', 'K', 0x03, 0x04};
    static constexpr std::uint8_t kZipEmpty[] = {'P', 'K', 0x05, 0x06};
    static constexpr std::uint8_t kZipSpanned[] = {'P', 'K', 0x07, 0x08};
    static constexpr std::uint8_t kAzpf[] = {'A', 'Z', 'P', 'F'};
    static constexpr std::uint8_t kAndroidBoot[] = {'A', 'N', 'D', 'R', 'O', 'I', 'D', '!'};
    // Android sparse image magic 0xED26FF3A in little-endian.
    static constexpr std::uint8_t kAndroidSparse[] = {0x3A, 0xFF, 0x26, 0xED};

    if (StartsWithBytes(header_bytes, kZipLocal, sizeof(kZipLocal)) ||
        StartsWithBytes(header_bytes, kZipEmpty, sizeof(kZipEmpty)) ||
        StartsWithBytes(header_bytes, kZipSpanned, sizeof(kZipSpanned))) {
        return PackageHeaderFormat::kZipArchive;
    }
    if (StartsWithBytes(header_bytes, kAzpf, sizeof(kAzpf))) {
        return PackageHeaderFormat::kAdamzSignedBundle;
    }
    if (StartsWithBytes(header_bytes, kAndroidBoot, sizeof(kAndroidBoot))) {
        return PackageHeaderFormat::kAndroidBootImage;
    }
    if (StartsWithBytes(header_bytes, kAndroidSparse, sizeof(kAndroidSparse))) {
        return PackageHeaderFormat::kAndroidSparseImage;
    }
    return PackageHeaderFormat::kUnknown;
}

PackageHeaderInspector::PackageHeaderInspector(const storage::StorageFileEngine& engine)
    : engine_(engine) {}

core::Result<PackageHeaderReport> PackageHeaderInspector::Inspect(
    const storage::StorageLocation& location,
    const std::string& opaque_entry_id) const {
    auto meta = engine_.GetMetadata(location, opaque_entry_id);
    if (!meta.ok()) {
        return core::Result<PackageHeaderReport>::Failure(meta.error());
    }
    const auto& entry = meta.value();
    if (entry.directory || !entry.readable || entry.size_bytes < 4) {
        return core::Result<PackageHeaderReport>::Failure(
            {core::ErrorCode::kPreconditionFailed,
             "Package entry must be a readable regular file of at least 4 bytes",
             "package-header-inspector", false, false});
    }

    const std::uint32_t to_read =
        static_cast<std::uint32_t>(std::min<std::uint64_t>(entry.size_bytes, kHeaderReadBytes));
    auto bytes = engine_.ReadRange(location, opaque_entry_id, 0, to_read);
    if (!bytes.ok()) {
        return core::Result<PackageHeaderReport>::Failure(bytes.error());
    }

    PackageHeaderReport report;
    report.display_name = entry.display_name;
    report.size_bytes = entry.size_bytes;
    report.detected_format = DetectPackageHeaderFormat(bytes.value());
    report.header_matches_extension =
        FormatMatchesFilename(report.detected_format, entry.display_name);
    report.signature_verified = false;
    return core::Result<PackageHeaderReport>::Success(std::move(report));
}

}  // namespace adamz::install
