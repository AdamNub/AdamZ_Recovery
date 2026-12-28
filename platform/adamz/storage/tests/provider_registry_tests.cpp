#include <cassert>
#include <string>
#include <vector>

#include "adamz/storage/provider_registry.h"

class NullStorage final : public adamz::storage::IStorageService {
public:
    adamz::core::Result<adamz::storage::StoragePage> List(
        const adamz::storage::StorageLocation&, const std::string&) override {
        return adamz::core::Result<adamz::storage::StoragePage>::Success({});
    }
    adamz::core::Result<adamz::storage::StorageEntry> Stat(
        const adamz::storage::StorageLocation&, const std::string&) override {
        return adamz::core::Result<adamz::storage::StorageEntry>::Failure(
            {adamz::core::ErrorCode::kTargetNotFound, "Not found", "", false, false});
    }
    adamz::core::Result<bool> Copy(
        const adamz::storage::StorageLocation&, const std::string&,
        const adamz::storage::StorageLocation&, const std::string&,
        const std::string&) override {
        return adamz::core::Result<bool>::Success(false);
    }
    adamz::core::Result<bool> Delete(
        const adamz::storage::StorageLocation&, const std::string&,
        const std::string&) override {
        return adamz::core::Result<bool>::Success(false);
    }
};

int main() {
    using namespace adamz::storage;
    StorageProviderRegistry registry;
    NullStorage provider;

    StorageProviderDescriptor descriptor{
        "local.files", "Local files", true, true, false, false, true};
    assert(registry.Register(descriptor, provider).ok());
    assert(!registry.Register(descriptor, provider).ok());

    auto found = registry.Describe("local.files");
    assert(found.ok());
    assert(found.value().read_only);
    assert(found.value().supports_listing);

    auto resolved = registry.Resolve({"local.files", "opaque-root"});
    assert(resolved.ok());
    assert(resolved.value() == &provider);

    auto invalid_location = registry.Resolve({"local.files", ""});
    assert(!invalid_location.ok());

    auto missing = registry.Resolve({"unknown", "opaque-root"});
    assert(!missing.ok());

    StorageProviderDescriptor unsafe_read_only{
        "bad.provider", "Bad", true, true, true, false, true};
    assert(!registry.Register(unsafe_read_only, provider).ok());

    assert(registry.Unregister("local.files"));
    assert(!registry.Describe("local.files").ok());
    return 0;
}
