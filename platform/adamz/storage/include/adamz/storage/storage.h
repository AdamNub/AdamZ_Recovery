#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::storage {

struct StorageLocation {
    std::string provider_id;
    std::string opaque_location_id;
};

struct StorageEntry {
    std::string opaque_entry_id;
    std::string display_name;
    std::uint64_t size_bytes{0};
    bool directory{false};
    bool readable{false};
    bool writable{false};
};

struct StoragePage {
    std::vector<StorageEntry> entries;
    std::string next_page_token;
};

// A bounded byte range returned by a read-only provider.
using StorageReadBuffer = std::vector<std::uint8_t>;

class IStorageService {
public:
    virtual ~IStorageService() = default;
    virtual core::Result<StoragePage> List(
        const StorageLocation& location, const std::string& page_token) = 0;
    virtual core::Result<StorageEntry> Stat(
        const StorageLocation& location, const std::string& opaque_entry_id) = 0;
    // Optional capability. Providers that do not implement content reads fail closed.
    virtual core::Result<StorageReadBuffer> Read(
        const StorageLocation&, const std::string&, std::uint64_t, std::uint32_t) {
        return core::Result<StorageReadBuffer>::Failure(
            {core::ErrorCode::kUnsupportedCapability,
             "Storage provider does not support content reads.", {}, false, false});
    }
    virtual core::Result<bool> Copy(
        const StorageLocation& source, const std::string& source_entry_id,
        const StorageLocation& destination, const std::string& destination_name,
        const std::string& authorization_reference) = 0;
    virtual core::Result<bool> Delete(
        const StorageLocation& location, const std::string& opaque_entry_id,
        const std::string& authorization_reference) = 0;
};

}  // namespace adamz::storage
