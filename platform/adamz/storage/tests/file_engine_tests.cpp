#include <cassert>
#include <algorithm>
#include <string>
#include <vector>

#include "adamz/storage/file_engine.h"

class FixtureStorage final : public adamz::storage::IStorageService {
public:
    adamz::core::Result<adamz::storage::StoragePage> List(
        const adamz::storage::StorageLocation&, const std::string&) override {
        return adamz::core::Result<adamz::storage::StoragePage>::Success(page);
    }
    adamz::core::Result<adamz::storage::StorageEntry> Stat(
        const adamz::storage::StorageLocation&, const std::string& id) override {
        return adamz::core::Result<adamz::storage::StorageEntry>::Success(
            {stat_id.empty() ? id : stat_id, "package.zip", 42, false, true, false});
    }
    adamz::core::Result<adamz::storage::StorageReadBuffer> Read(
        const adamz::storage::StorageLocation&, const std::string&,
        std::uint64_t offset, std::uint32_t length) override {
        const std::string value = "package-content";
        if (offset > value.size()) return adamz::core::Result<adamz::storage::StorageReadBuffer>::Failure(
            {adamz::core::ErrorCode::kInvalidArgument, "offset", {}, false, false});
        const auto count = std::min<std::size_t>(length, value.size() - offset);
        return adamz::core::Result<adamz::storage::StorageReadBuffer>::Success(
            adamz::storage::StorageReadBuffer(value.begin() + offset,
                                               value.begin() + offset + count));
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
    adamz::storage::StoragePage page{{{"entry-1", "package.zip", 42, false, true, false}}, "page-2"};
    std::string stat_id;
};

int main() {
    using namespace adamz::storage;
    FixtureStorage provider;
    StorageFileEngine engine(provider);
    const StorageLocation root{"local.files", "opaque-root"};

    auto page = engine.ListPage(root);
    assert(page.ok());
    assert(page.value().entries.size() == 1);
    assert(page.value().next_page_token == "page-2");

    auto metadata = engine.GetMetadata(root, "entry-1");
    assert(metadata.ok());
    assert(metadata.value().size_bytes == 42);

    auto content = engine.ReadRange(root, "entry-1", 0, 7);
    assert(content.ok());
    assert(std::string(content.value().begin(), content.value().end()) == "package");
    auto oversized_read = engine.ReadRange(root, "entry-1", 0, 1024U * 1024U + 1U);
    assert(!oversized_read.ok());


    auto bad_location = engine.ListPage({"local.files", "../etc"});
    assert(bad_location.ok()); // Opaque identifiers are not interpreted as paths.

    provider.page.entries[0].display_name = "../escape";
    assert(!engine.ListPage(root).ok());

    provider.page.entries[0].display_name = "safe.zip";
    provider.stat_id = "different-entry";
    assert(!engine.GetMetadata(root, "entry-1").ok());

    auto invalid_token = engine.ListPage(root, std::string("bad\n token"));
    assert(!invalid_token.ok());
    return 0;
}
