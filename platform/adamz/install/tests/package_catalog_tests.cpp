#include "adamz/install/package_catalog.h"

#include <cstdlib>
#include <iostream>

using namespace adamz;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

class FakeStorage final : public storage::IStorageService {
public:
    core::Result<storage::StoragePage> List(const storage::StorageLocation&,
                                            const std::string&) override {
        storage::StoragePage p;
        p.entries = {
            {"e1", "AdamzOS-1.0.AZP", 1024, false, true, false},
            {"e2", "update.zip", 2048, false, true, false},
            {"e3", "boot.img", 512, false, true, false},
            {"e4", "huge.zip", 99999, false, true, false},
            {"e5", "notes.txt", 100, false, true, false},
            {"e6", "dir.zip", 100, true, true, false},
            {"e7", "unreadable.zip", 100, false, false, false},
            {"e8", "empty.zip", 0, false, true, false},
        };
        return core::Result<storage::StoragePage>::Success(p);
    }
    core::Result<storage::StorageEntry> Stat(const storage::StorageLocation&,
                                             const std::string&) override {
        return core::Result<storage::StorageEntry>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", "", false, false});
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
    Check(install::ClassifyPackageFilename("ota.ZIP") == install::PackageKind::kFlashableZip,
          "zip classified");
    Check(install::ClassifyPackageFilename("pkg.azp") == install::PackageKind::kAdamzPackage,
          "azp classified");
    Check(install::ClassifyPackageFilename("boot.img") == install::PackageKind::kRawImage,
          "img classified");
    Check(install::ClassifyPackageFilename(".zip") == install::PackageKind::kUnknown,
          "bare extension rejected");

    FakeStorage service;
    storage::StorageFileEngine engine(service);
    install::PackageCatalogService catalog(engine);
    const storage::StorageLocation loc{"prov", "loc"};

    install::PackageDiscoveryOptions opts;
    opts.max_package_bytes = 4096;
    opts.include_raw_images = true;
    opts.include_oversized = false;
    auto found = catalog.Discover(loc, "", opts);
    Check(found.ok() && found.value().size() == 3, "only valid readable packages returned");
    Check(found.value()[0].display_name == "AdamzOS-1.0.AZP", "sorted case-insensitively");
    Check(found.value()[1].display_name == "boot.img", "raw image included");
    Check(found.value()[2].display_name == "update.zip", "zip included");

    opts.include_raw_images = false;
    opts.include_oversized = true;
    auto with_huge = catalog.Discover(loc, "", opts);
    Check(with_huge.ok() && with_huge.value().size() == 3, "raw excluded and oversized included");
    Check(with_huge.value()[1].display_name == "huge.zip" && !with_huge.value()[1].within_size_limit,
          "oversized entry flagged");

    std::cout << "All package catalog tests passed\n";
    return 0;
}
