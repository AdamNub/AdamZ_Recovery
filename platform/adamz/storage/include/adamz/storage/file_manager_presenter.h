#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "adamz/storage/file_engine.h"

namespace adamz::storage {

enum class FileSortField {
    kName,
    kSize,
};

struct FileBrowseOptions {
    std::string search_text;  // Case-insensitive ASCII substring match on display_name.
    FileSortField sort_by{FileSortField::kName};
    bool ascending{true};
    bool directories_first{true};
    bool include_hidden{false};  // Hides leading-dot entries by default.
};

enum class FileMutationKind {
    kCopy,
    kMove,
    kDelete,
};

struct FileMutationRequest {
    FileMutationKind kind{FileMutationKind::kCopy};
    StorageLocation source_location;
    std::string source_entry_id;
    std::string source_display_name;
    StorageLocation destination_location;
    std::string destination_name;
    // UI acknowledgement only; never trusted authorization for execution.
    bool user_confirmed{false};
};

// High-level read-only file browser presenter and mutation request validator.
// All listing/metadata goes through StorageFileEngine using opaque entry IDs.
// Mutation requests are strictly validated (never executed here).
class FileManagerPresenter final {
public:
    explicit FileManagerPresenter(const StorageFileEngine& engine);

    core::Result<StoragePage> Browse(const StorageLocation& location,
                                     const std::string& page_token = {},
                                     const FileBrowseOptions& options = {}) const;

    // Validates request shape and UI acknowledgement before handing it to Core.
    // This does not authorize execution; Core must consume a trusted one-time grant.
    core::Result<bool> ValidateMutationRequest(const FileMutationRequest& request) const;

private:
    const StorageFileEngine& engine_;
};

}  // namespace adamz::storage
