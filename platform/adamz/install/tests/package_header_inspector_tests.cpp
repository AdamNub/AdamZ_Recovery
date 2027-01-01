#include "adamz/install/package_header_inspector.h"

#include <cstdlib>
#include <iostream>
#include <map>
#include <vector>

using namespace adamz;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

class FakePackageStorage final : public storage::IStorageService {
public:
    std::map<std::string, std::pair<storage::StorageEntry, std::vector<std::uint8_t>>> files;

    core::Result<storage::StoragePage> List(const storage::StorageLocation&,
                                            const std::string&) override {
        return core::Result<storage::StoragePage>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", "", false, false});
    }
    core::Result<storage::StorageEntry> Stat(const storage::StorageLocation&,
                                             const std::string& id) override {
        const auto it = files.find(id);
        if (it == files.end()) {
            return core::Result<storage::StorageEntry>::Failure(
                {core::ErrorCode::kTargetNotFound, "missing", "", false, false});
        }
        return core::Result<storage::StorageEntry>::Success(it->second.first);
    }
    core::Result<storage::StorageReadBuffer> Read(const storage::StorageLocation&,
                                                  const std::string& id,
                                                  std::uint64_t offset,
                                                  std::uint32_t length) override {
        const auto it = files.find(id);
        if (it == files.end()) {
            return core::Result<storage::StorageReadBuffer>::Failure(
                {core::ErrorCode::kTargetNotFound, "missing", "", false, false});
        }
        const auto& data = it->second.second;
        if (offset >= data.size()) return core::Result<storage::StorageReadBuffer>::Success({});
        const std::size_t avail = data.size() - static_cast<std::size_t>(offset);
        const std::size_t n = avail < length ? avail : length;
        return core::Result<storage::StorageReadBuffer>::Success(
            {data.begin() + static_cast<std::ptrdiff_t>(offset),
             data.begin() + static_cast<std::ptrdiff_t>(offset + n)});
    }
    core::Result<bool> Copy(const storage::StorageLocation&, const std::string&,
                            const storage::StorageLocation&, const std::string&,
                            const std::string&) override {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", "", false, false});
    }
    core::Result<bool> Delete(const storage::StorageLocation&, const std::string&,
                              const std::string&) override {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", "", false, false});
    }
};

}  // namespace

int main() {
    Check(install::DetectPackageHeaderFormat({'P', 'K', 0x03, 0x04, 0, 0}) ==
              install::PackageHeaderFormat::kZipArchive,
          "zip magic detected");
    Check(install::DetectPackageHeaderFormat({'A', 'Z', 'P', 'F', 1, 0}) ==
              install::PackageHeaderFormat::kAdamzSignedBundle,
          "azpf magic detected");
    Check(install::DetectPackageHeaderFormat({'A', 'N', 'D', 'R', 'O', 'I', 'D', '!'}) ==
              install::PackageHeaderFormat::kAndroidBootImage,
          "android boot magic detected");
    Check(install::DetectPackageHeaderFormat({0x3A, 0xFF, 0x26, 0xED}) ==
              install::PackageHeaderFormat::kAndroidSparseImage,
          "android sparse magic detected");
    Check(install::DetectPackageHeaderFormat({'B', 'A', 'D', '!'}) ==
              install::PackageHeaderFormat::kUnknown,
          "unknown magic classified safely");

    FakePackageStorage store;
    store.files["z1"] = {{"z1", "ota.zip", 16, false, true, false},
                         {'P', 'K', 0x03, 0x04, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};
    store.files["spoof"] = {{"spoof", "fake.zip", 8, false, true, false},
                            {'M', 'Z', 0x90, 0x00, 0, 0, 0, 0}};
    store.files["tiny"] = {{"tiny", "bad.img", 2, false, true, false}, {0x01, 0x02}};

    storage::StorageFileEngine engine(store);
    install::PackageHeaderInspector inspector(engine);
    const storage::StorageLocation loc{"prov", "loc"};

    auto zip_report = inspector.Inspect(loc, "z1");
    Check(zip_report.ok(), "valid zip inspected");
    Check(zip_report.value().detected_format == install::PackageHeaderFormat::kZipArchive &&
              zip_report.value().header_matches_extension &&
              !zip_report.value().signature_verified,
          "zip matches extension and never claims signature verified");

    auto spoof_report = inspector.Inspect(loc, "spoof");
    Check(spoof_report.ok() &&
              spoof_report.value().detected_format == install::PackageHeaderFormat::kUnknown &&
              !spoof_report.value().header_matches_extension,
          "spoofed zip extension flagged");

    Check(!inspector.Inspect(loc, "tiny").ok(), "tiny file rejected");

    std::cout << "All package header inspector tests passed\n";
    return 0;
}
