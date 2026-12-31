#include "adamz/storage/file_engine.h"

#include <utility>
#include <algorithm>

namespace adamz::storage {
namespace {
core::Error Invalid(const std::string& message) {
    return core::Error{core::ErrorCode::kInvalidArgument, message, "", false, false};
}
core::Error Integrity(const std::string& message) {
    return core::Error{core::ErrorCode::kIntegrityFailure, message, "", false, false};
}
bool HasControlCharacter(const std::string& value) {
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7f) return true;
    }
    return false;
}
}  // namespace

StorageFileEngine::StorageFileEngine(IStorageService& service,
                                     FileEngineLimits limits)
    : service_(service), limits_(limits) {}

bool StorageFileEngine::ValidLocation(const StorageLocation& location) const {
    return !location.provider_id.empty() &&
           location.provider_id.size() <= limits_.max_identifier_bytes &&
           !location.opaque_location_id.empty() &&
           location.opaque_location_id.size() <= limits_.max_identifier_bytes &&
           !HasControlCharacter(location.provider_id) &&
           !HasControlCharacter(location.opaque_location_id);
}

bool StorageFileEngine::ValidEntry(const StorageEntry& entry) const {
    const auto& name = entry.display_name;
    return !entry.opaque_entry_id.empty() &&
           entry.opaque_entry_id.size() <= limits_.max_identifier_bytes &&
           !HasControlCharacter(entry.opaque_entry_id) &&
           !name.empty() && name.size() <= limits_.max_display_name_bytes &&
           name != "." && name != ".." &&
           name.find('/') == std::string::npos &&
           name.find('\\') == std::string::npos &&
           !HasControlCharacter(name);
}

core::Result<StoragePage> StorageFileEngine::ListPage(
    const StorageLocation& location, const std::string& page_token) const {
    if (!ValidLocation(location) ||
        page_token.size() > limits_.max_identifier_bytes ||
        HasControlCharacter(page_token)) {
        return core::Result<StoragePage>::Failure(
            Invalid("Storage location or pagination token is invalid."));
    }

    auto result = service_.List(location, page_token);
    if (!result.ok()) return result;

    const auto& page = result.value();
    if (page.entries.size() > limits_.max_page_entries ||
        page.next_page_token.size() > limits_.max_identifier_bytes ||
        HasControlCharacter(page.next_page_token)) {
        return core::Result<StoragePage>::Failure(
            Integrity("Storage provider returned an oversized or invalid page."));
    }
    for (const auto& entry : page.entries) {
        if (!ValidEntry(entry)) {
            return core::Result<StoragePage>::Failure(
                Integrity("Storage provider returned invalid entry metadata."));
        }
    }
    return result;
}

core::Result<StorageEntry> StorageFileEngine::GetMetadata(
    const StorageLocation& location, const std::string& opaque_entry_id) const {
    if (!ValidLocation(location) || opaque_entry_id.empty() ||
        opaque_entry_id.size() > limits_.max_identifier_bytes ||
        HasControlCharacter(opaque_entry_id)) {
        return core::Result<StorageEntry>::Failure(
            Invalid("Storage location or entry identifier is invalid."));
    }

    auto result = service_.Stat(location, opaque_entry_id);
    if (!result.ok()) return result;
    if (result.value().opaque_entry_id != opaque_entry_id ||
        !ValidEntry(result.value())) {
        return core::Result<StorageEntry>::Failure(
            Integrity("Storage provider returned mismatched or invalid metadata."));
    }
    return result;
}


core::Result<StorageReadBuffer> StorageFileEngine::ReadRange(
    const StorageLocation& location, const std::string& opaque_entry_id,
    std::uint64_t offset, std::uint32_t length) const {
    if (!ValidLocation(location) || opaque_entry_id.empty() ||
        opaque_entry_id.size() > limits_.max_identifier_bytes ||
        HasControlCharacter(opaque_entry_id) || length == 0 ||
        limits_.max_read_bytes == 0 || limits_.max_read_bytes > 1024U * 1024U ||
        length > limits_.max_read_bytes) {
        return core::Result<StorageReadBuffer>::Failure(
            Invalid("Storage read request is invalid or exceeds the configured bound."));
    }

    auto metadata = service_.Stat(location, opaque_entry_id);
    if (!metadata.ok()) return core::Result<StorageReadBuffer>::Failure(metadata.error());
    if (metadata.value().opaque_entry_id != opaque_entry_id ||
        !ValidEntry(metadata.value()) || metadata.value().directory ||
        !metadata.value().readable) {
        return core::Result<StorageReadBuffer>::Failure(
            Integrity("Storage provider did not return a readable regular-file entry."));
    }
    if (offset > metadata.value().size_bytes) {
        return core::Result<StorageReadBuffer>::Failure(
            Invalid("Storage read offset exceeds the file size."));
    }

    auto result = service_.Read(location, opaque_entry_id, offset, length);
    if (!result.ok()) return result;
    const auto maximum = static_cast<std::size_t>(
        std::min<std::uint64_t>(length, metadata.value().size_bytes - offset));
    if (result.value().size() > maximum) {
        return core::Result<StorageReadBuffer>::Failure(
            Integrity("Storage provider returned more bytes than the requested range."));
    }
    return result;
}

}  // namespace adamz::storage
