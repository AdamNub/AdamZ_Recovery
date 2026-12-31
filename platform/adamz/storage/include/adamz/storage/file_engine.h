#pragma once

#include <cstddef>
#include <string>

#include "adamz/storage/storage.h"

namespace adamz::storage {

struct FileEngineLimits {
    std::size_t max_page_entries{256};
    std::size_t max_identifier_bytes{512};
    std::size_t max_display_name_bytes{255};
    std::size_t max_read_bytes{1024U * 1024U};
};

// Read-only validation facade. It never converts opaque IDs into filesystem
// paths and never performs writes, mounts, or block-device operations.
class StorageFileEngine {
public:
    explicit StorageFileEngine(IStorageService& service,
                               FileEngineLimits limits = {});

    core::Result<StoragePage> ListPage(
        const StorageLocation& location,
        const std::string& page_token = {}) const;
    core::Result<StorageEntry> GetMetadata(
        const StorageLocation& location,
        const std::string& opaque_entry_id) const;
    core::Result<StorageReadBuffer> ReadRange(
        const StorageLocation& location, const std::string& opaque_entry_id,
        std::uint64_t offset, std::uint32_t length) const;

private:
    bool ValidLocation(const StorageLocation& location) const;
    bool ValidEntry(const StorageEntry& entry) const;

    IStorageService& service_;
    FileEngineLimits limits_;
};

}  // namespace adamz::storage
