#include "adamz/storage/file_manager_presenter.h"

#include <cstdlib>
#include <iostream>

using namespace adamz;
using namespace adamz::storage;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

class FakeStorage final : public IStorageService {
public:
    core::Result<StoragePage> List(const StorageLocation&, const std::string&) override {
        StoragePage p;
        p.entries = {
            {"e1", "zebra.zip", 500, false, true, false},
            {"e2", "alpha.img", 2000, false, true, false},
            {"e3", "backups", 0, true, true, false},
            {"e4", ".hidden", 10, false, true, false},
            {"e5", "ROM-Update.ZIP", 1000, false, true, false},
        };
        p.next_page_token = "tok-2";
        return core::Result<StoragePage>::Success(p);
    }
    core::Result<StorageEntry> Stat(const StorageLocation&, const std::string&) override {
        return core::Result<StorageEntry>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", "", false, false});
    }
    core::Result<bool> Copy(const StorageLocation&, const std::string&,
                            const StorageLocation&, const std::string&,
                            const std::string&) override {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", "", false, false});
    }
    core::Result<bool> Delete(const StorageLocation&, const std::string&,
                              const std::string&) override {
        return core::Result<bool>::Failure(
            {core::ErrorCode::kUnsupportedCapability, "unused", "", false, false});
    }
};

}  // namespace

int main() {
    FakeStorage service;
    StorageFileEngine engine(service);
    FileManagerPresenter presenter(engine);
    const StorageLocation loc{"prov-1", "loc-1"};

    // Default browse: hides dotfiles, dirs first, alphabetical case-insensitive.
    auto invalid_location = presenter.Browse(StorageLocation{});
    Check(!invalid_location.ok(), "invalid storage location rejected before provider call");
    auto invalid_sort = FileBrowseOptions{};
    invalid_sort.sort_by = static_cast<FileSortField>(99);
    Check(!presenter.Browse(loc, "", invalid_sort).ok(), "unknown sort mode rejected");
    auto page = presenter.Browse(loc);
    Check(page.ok(), "default browse succeeds");
    Check(page.value().next_page_token == "tok-2", "pagination token preserved");
    Check(page.value().entries.size() == 4, "hidden file excluded by default");
    Check(page.value().entries[0].display_name == "backups", "directory sorted first");
    Check(page.value().entries[1].display_name == "alpha.img", "alpha before rom");
    Check(page.value().entries[2].display_name == "ROM-Update.ZIP", "case-insensitive sort");
    Check(page.value().entries[3].display_name == "zebra.zip", "zebra last");

    // Search + include hidden + sort by size descending.
    FileBrowseOptions opts;
    opts.search_text = "zip";
    opts.sort_by = FileSortField::kSize;
    opts.ascending = false;
    opts.include_hidden = true;
    auto searched = presenter.Browse(loc, "", opts);
    Check(searched.ok() && searched.value().entries.size() == 2, "search filters case-insensitively");
    Check(searched.value().entries[0].display_name == "ROM-Update.ZIP", "larger file first");

    // Mutation validation.
    FileMutationRequest req;
    req.kind = FileMutationKind::kDelete;
    req.source_location = loc;
    req.source_entry_id = "e1";
    req.user_confirmed = false;
    Check(!presenter.ValidateMutationRequest(req).ok(), "unconfirmed delete rejected");

    req.user_confirmed = true;
    Check(presenter.ValidateMutationRequest(req).ok(), "confirmed delete validated");

    req.kind = static_cast<FileMutationKind>(99);
    Check(!presenter.ValidateMutationRequest(req).ok(), "unknown mutation kind rejected");
    req.kind = FileMutationKind::kCopy;
    req.destination_location = loc;
    req.destination_name = "../escape.zip";
    Check(!presenter.ValidateMutationRequest(req).ok(), "traversal destination rejected");

    req.destination_name = "safe_copy.zip";
    Check(presenter.ValidateMutationRequest(req).ok(), "valid copy request accepted");

    std::cout << "All file manager presenter tests passed\n";
    return 0;
}
