#include "adamz/storage/file_manager_presenter.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace adamz::storage {
namespace {

constexpr std::size_t kMaxSearchLength = 128;
constexpr std::size_t kMaxNameLength = 255;

core::Error MakeError(core::ErrorCode code, const std::string& message) {
    return {code, message, "file-manager-presenter", false, false};
}

std::string ToLowerAscii(const std::string& input) {
    std::string out = input;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool IsSafeSearch(const std::string& text) {
    if (text.size() > kMaxSearchLength) return false;
    return std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return c >= 0x20 && c <= 0x7e;
    });
}

bool IsSafeFileName(const std::string& name) {
    if (name.empty() || name.size() > kMaxNameLength || name == "." || name == "..") {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return c >= 0x20 && c != 0x7f && c != '/' && c != '\\';
    });
}

bool IsValidLocation(const StorageLocation& loc) {
    return !loc.provider_id.empty() && !loc.opaque_location_id.empty() &&
           loc.provider_id.size() <= 128 && loc.opaque_location_id.size() <= 512;
}

}  // namespace

FileManagerPresenter::FileManagerPresenter(const StorageFileEngine& engine)
    : engine_(engine) {}

core::Result<StoragePage> FileManagerPresenter::Browse(
    const StorageLocation& location,
    const std::string& page_token,
    const FileBrowseOptions& options) const {
    if (!IsValidLocation(location) || page_token.size() > 512 ||
        (options.sort_by != FileSortField::kName && options.sort_by != FileSortField::kSize)) {
        return core::Result<StoragePage>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Browse location, page token, or sort mode is invalid"));
    }
    if (!IsSafeSearch(options.search_text)) {
        return core::Result<StoragePage>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Search text is invalid"));
    }

    auto page = engine_.ListPage(location, page_token);
    if (!page.ok()) return page;

    const std::string needle = ToLowerAscii(options.search_text);
    StoragePage filtered;
    filtered.next_page_token = page.value().next_page_token;
    filtered.entries.reserve(page.value().entries.size());

    for (const auto& entry : page.value().entries) {
        if (!options.include_hidden && !entry.display_name.empty() &&
            entry.display_name.front() == '.') {
            continue;
        }
        if (!needle.empty() &&
            ToLowerAscii(entry.display_name).find(needle) == std::string::npos) {
            continue;
        }
        filtered.entries.push_back(entry);
    }

    std::sort(filtered.entries.begin(), filtered.entries.end(),
              [&options](const StorageEntry& a, const StorageEntry& b) {
                  if (options.directories_first && a.directory != b.directory) {
                      return a.directory;
                  }
                  if (options.sort_by == FileSortField::kSize && !a.directory && !b.directory &&
                      a.size_bytes != b.size_bytes) {
                      return options.ascending ? (a.size_bytes < b.size_bytes)
                                               : (a.size_bytes > b.size_bytes);
                  }
                  const std::string al = ToLowerAscii(a.display_name);
                  const std::string bl = ToLowerAscii(b.display_name);
                  if (al != bl) {
                      return options.ascending ? (al < bl) : (al > bl);
                  }
                  return a.opaque_entry_id < b.opaque_entry_id;
              });

    return core::Result<StoragePage>::Success(std::move(filtered));
}

core::Result<bool> FileManagerPresenter::ValidateMutationRequest(
    const FileMutationRequest& request) const {
    if (request.kind != FileMutationKind::kCopy &&
        request.kind != FileMutationKind::kMove &&
        request.kind != FileMutationKind::kDelete) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Unknown file mutation kind"));
    }
    if (!IsValidLocation(request.source_location) ||
        request.source_entry_id.empty() || request.source_entry_id.size() > 512) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kInvalidArgument, "Source location or entry ID is invalid"));
    }
    if (!request.user_confirmed) {
        return core::Result<bool>::Failure(
            MakeError(core::ErrorCode::kAuthorizationRequired,
                      "User confirmation is required for file mutations"));
    }
    if (request.kind == FileMutationKind::kCopy || request.kind == FileMutationKind::kMove) {
        if (!IsValidLocation(request.destination_location)) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument, "Destination location is invalid"));
        }
        if (!IsSafeFileName(request.destination_name)) {
            return core::Result<bool>::Failure(
                MakeError(core::ErrorCode::kInvalidArgument, "Destination name is unsafe"));
        }
    }
    return core::Result<bool>::Success(true);
}

}  // namespace adamz::storage
