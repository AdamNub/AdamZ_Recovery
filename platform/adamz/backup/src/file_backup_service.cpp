#include "adamz/backup/file_backup_service.h"

#include <algorithm>
#include <set>
#include <utility>

namespace adamz::backup {
namespace {
constexpr std::uint32_t kMaximumChunkBytes = 1024U * 1024U;

core::Error Error(core::ErrorCode code, const std::string& message) {
    return {code, message, "file-backup", false, false};
}

bool ValidComponent(const std::string& name) {
    if (name.empty() || name == "." || name == ".." || name.size() > 255) return false;
    for (const unsigned char c : name) {
        if (c == '/' || c == '\\' || c == 0 || c < 0x20 || c == 0x7f) return false;
    }
    return true;
}

bool ValidEntry(const FileBackupEntry& entry) {
    if (entry.opaque_entry_id.empty() || entry.opaque_entry_id.size() > 512 ||
        !ValidComponent(entry.name)) return false;
    if (entry.type == FileBackupEntryType::kDirectory) return entry.size_bytes == 0;
    return entry.type == FileBackupEntryType::kRegularFile;
}

bool SameEntry(const FileBackupEntry& a, const FileBackupEntry& b) {
    return a.opaque_entry_id == b.opaque_entry_id && a.name == b.name &&
        a.type == b.type && a.size_bytes == b.size_bytes &&
        a.mode == b.mode && a.modified_time_ns == b.modified_time_ns &&
        a.change_time_ns == b.change_time_ns;
}
}  // namespace

FileBackupService::FileBackupService(
    IFileBackupSource& source, IFileBackupArchive& archive,
    IFileBackupApprovalGate& approvals, IBackupDigestProvider& digests,
    FileBackupLimits limits)
    : source_(source), archive_(archive), approvals_(approvals), digests_(digests), limits_(limits) {}

core::Result<std::string> FileBackupService::Create(
    const std::string& destination_reference,
    const std::vector<std::string>& selected_entry_ids,
    const std::string& authorization_reference) {
    if (destination_reference.empty() || destination_reference.size() > 1024 ||
        authorization_reference.empty() || authorization_reference.size() > 512 ||
        selected_entry_ids.empty() || selected_entry_ids.size() > limits_.max_entries ||
        limits_.chunk_bytes == 0 || limits_.chunk_bytes > kMaximumChunkBytes ||
        limits_.max_entries == 0 || limits_.max_depth == 0 ||
        limits_.max_path_bytes == 0 || limits_.max_page_entries == 0 ||
        limits_.max_pages_per_directory == 0 || limits_.max_total_bytes == 0) {
        return core::Result<std::string>::Failure(
            Error(core::ErrorCode::kInvalidArgument, "File backup request or configured limits are invalid."));
    }

    std::set<std::string> selected_unique;
    for (const auto& id : selected_entry_ids) {
        if (id.empty() || id.size() > 512 || !selected_unique.insert(id).second) {
            return core::Result<std::string>::Failure(
                Error(core::ErrorCode::kInvalidArgument, "Selection contains an invalid or duplicate entry reference."));
        }
    }

    auto approval = approvals_.ConsumeApproval(
        authorization_reference, destination_reference, selected_entry_ids);
    if (!approval.ok()) return core::Result<std::string>::Failure(approval.error());
    if (!approval.value()) {
        return core::Result<std::string>::Failure(
            Error(core::ErrorCode::kAuthorizationRequired, "File backup approval was rejected."));
    }

    auto transaction = archive_.Begin(destination_reference);
    if (!transaction.ok()) return core::Result<std::string>::Failure(transaction.error());
    if (transaction.value().empty() || transaction.value().size() > 512) {
        return core::Result<std::string>::Failure(
            Error(core::ErrorCode::kRecoveryRequired, "Archive returned an invalid transaction reference."));
    }

    const auto abort_with = [&](const core::Error& failure) {
        auto aborted = archive_.Abort(transaction.value());
        if (!aborted.ok() || !aborted.value()) {
            return core::Result<std::string>::Failure(
                {core::ErrorCode::kRecoveryRequired,
                 "File backup failed and staged archive cleanup could not be confirmed.",
                 "file-backup", false, true});
        }
        return core::Result<std::string>::Failure(failure);
    };

    FileBackupManifest manifest;
    std::set<std::string> paths;
    std::uint64_t total_bytes = 0;

    struct PendingDirectory { FileBackupEntry entry; std::string path; std::size_t depth; };
    std::vector<PendingDirectory> directories;

    const auto add_file = [&](const FileBackupEntry& entry, const std::string& path)
        -> core::Result<bool> {
        auto current = source_.Stat(entry.opaque_entry_id);
        if (!current.ok()) return core::Result<bool>::Failure(current.error());
        if (!SameEntry(entry, current.value()) || entry.type != FileBackupEntryType::kRegularFile) {
            return core::Result<bool>::Failure(
                Error(core::ErrorCode::kPreconditionFailed, "Selected file changed before it could be backed up."));
        }
        if (entry.size_bytes > limits_.max_total_bytes - total_bytes) {
            return core::Result<bool>::Failure(
                Error(core::ErrorCode::kResourceBusy, "File backup exceeds the configured total-size limit."));
        }
        auto digest_result = digests_.CreateSha256();
        if (!digest_result.ok()) return core::Result<bool>::Failure(digest_result.error());
        auto digest = std::move(digest_result.value());
        if (!digest) return core::Result<bool>::Failure(
            Error(core::ErrorCode::kInternalError, "Digest provider returned no SHA-256 session."));
        FileBackupRecord record{path, entry.type, entry.size_bytes, entry.mode,
            entry.modified_time_ns, entry.change_time_ns, {}};
        std::uint64_t offset = 0;
        while (offset < entry.size_bytes) {
            const auto length = static_cast<std::uint32_t>(
                std::min<std::uint64_t>(entry.size_bytes - offset, limits_.chunk_bytes));
            auto bytes = source_.Read(entry.opaque_entry_id, offset, length);
            if (!bytes.ok()) return core::Result<bool>::Failure(bytes.error());
            if (bytes.value().size() != length) {
                return core::Result<bool>::Failure(
                    Error(core::ErrorCode::kIoFailure, "File source returned a short read."));
            }
            auto after_read = source_.Stat(entry.opaque_entry_id);
            if (!after_read.ok()) return core::Result<bool>::Failure(after_read.error());
            if (!SameEntry(entry, after_read.value())) {
                return core::Result<bool>::Failure(
                    Error(core::ErrorCode::kPreconditionFailed, "File changed while being backed up."));
            }
            auto hashed = digest->Update(bytes.value());
            if (!hashed.ok() || !hashed.value()) return core::Result<bool>::Failure(
                hashed.ok() ? Error(core::ErrorCode::kIntegrityFailure, "File digest update failed.") : hashed.error());
            auto written = archive_.WriteChunk(transaction.value(), path, offset, bytes.value());
            if (!written.ok()) return core::Result<bool>::Failure(written.error());
            if (!written.value()) return core::Result<bool>::Failure(
                Error(core::ErrorCode::kIoFailure, "Archive rejected a file data chunk."));
            offset += length;
        }
        auto final_digest = digest->Finish();
        if (!final_digest.ok()) return core::Result<bool>::Failure(final_digest.error());
        const bool valid_digest = final_digest.value().size() == 64 &&
            std::all_of(final_digest.value().begin(), final_digest.value().end(), [](unsigned char ch) {
                return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
                       (ch >= 'A' && ch <= 'F');
            });
        if (!valid_digest) return core::Result<bool>::Failure(
            Error(core::ErrorCode::kIntegrityFailure, "Digest provider returned an invalid SHA-256 value."));
        record.content_digest = final_digest.value();
        // Revalidate even empty files: they perform no Read() call, and the
        // final metadata check closes the gap between the initial snapshot
        // and publication of the manifest entry.
        auto final_source = source_.Stat(entry.opaque_entry_id);
        if (!final_source.ok()) return core::Result<bool>::Failure(final_source.error());
        if (!SameEntry(entry, final_source.value())) {
            return core::Result<bool>::Failure(
                Error(core::ErrorCode::kPreconditionFailed,
                      "File changed before its backup metadata was committed."));
        }
        auto added = archive_.AddEntry(transaction.value(), record);
        if (!added.ok()) return core::Result<bool>::Failure(added.error());
        if (!added.value()) return core::Result<bool>::Failure(
            Error(core::ErrorCode::kIoFailure, "Archive rejected file metadata."));
        if (entry.size_bytes > limits_.max_total_bytes - total_bytes) {
            return core::Result<bool>::Failure(
                Error(core::ErrorCode::kResourceBusy, "File backup size accounting overflowed."));
        }
        total_bytes += entry.size_bytes;
        manifest.entries.push_back(std::move(record));
        manifest.total_bytes = total_bytes;
        return core::Result<bool>::Success(true);
    };

    const auto add_directory = [&](const FileBackupEntry& entry, const std::string& path)
        -> core::Result<bool> {
        FileBackupRecord record{path, entry.type, 0, entry.mode,
            entry.modified_time_ns, entry.change_time_ns, {}};
        auto added = archive_.AddEntry(transaction.value(), record);
        if (!added.ok()) return core::Result<bool>::Failure(added.error());
        if (!added.value()) return core::Result<bool>::Failure(
            Error(core::ErrorCode::kIoFailure, "Archive rejected directory metadata."));
        manifest.entries.push_back(std::move(record));
        return core::Result<bool>::Success(true);
    };

    const auto process_entry = [&](const FileBackupEntry& entry, const std::string& path,
                                   std::size_t depth) -> core::Result<bool> {
        if (!ValidEntry(entry) || path.empty() || path.size() > limits_.max_path_bytes ||
            depth > limits_.max_depth || !paths.insert(path).second ||
            manifest.entries.size() >= limits_.max_entries) {
            return core::Result<bool>::Failure(
                Error(core::ErrorCode::kInvalidArgument, "Archive tree contains an unsafe path or exceeds traversal limits."));
        }
        auto current = source_.Stat(entry.opaque_entry_id);
        if (!current.ok()) return core::Result<bool>::Failure(current.error());
        if (!SameEntry(entry, current.value())) {
            return core::Result<bool>::Failure(
                Error(core::ErrorCode::kPreconditionFailed, "File or directory changed during tree enumeration."));
        }
        if (entry.type == FileBackupEntryType::kDirectory) {
            auto added = add_directory(entry, path);
            if (!added.ok()) return added;
            directories.push_back({entry, path, depth});
            return core::Result<bool>::Success(true);
        }
        return add_file(entry, path);
    };

    for (const auto& selected_id : selected_entry_ids) {
        auto selected = source_.Stat(selected_id);
        if (!selected.ok()) return abort_with(selected.error());
        if (!ValidEntry(selected.value())) {
            return abort_with(Error(core::ErrorCode::kInvalidArgument, "Selected entry is not a safe regular file or directory."));
        }
        auto processed = process_entry(selected.value(), selected.value().name, 0);
        if (!processed.ok()) return abort_with(processed.error());

        while (!directories.empty()) {
            auto directory = std::move(directories.back());
            directories.pop_back();
            const std::string directory_id = directory.entry.opaque_entry_id;
            std::string page_token;
            std::set<std::string> page_tokens;
            bool finished = false;
            for (std::size_t page = 0; page < limits_.max_pages_per_directory; ++page) {
                std::string next;
                auto children = source_.ListChildren(directory_id, page_token, &next);
                if (!children.ok()) return abort_with(children.error());
                if (children.value().size() > limits_.max_page_entries) {
                    return abort_with(Error(core::ErrorCode::kIntegrityFailure, "Directory source returned an oversized page."));
                }
                for (const auto& child : children.value()) {
                    if (!ValidEntry(child)) {
                        return abort_with(Error(core::ErrorCode::kIntegrityFailure, "Directory contains a symlink, special file, or invalid entry."));
                    }
                    const std::string child_path = directory.path + "/" + child.name;
                    auto child_result = process_entry(child, child_path, directory.depth + 1);
                    if (!child_result.ok()) return abort_with(child_result.error());
                }
                if (next.empty()) { finished = true; break; }
                if (next.size() > 512 || next == page_token || !page_tokens.insert(next).second) {
                    return abort_with(Error(core::ErrorCode::kIntegrityFailure, "Directory pagination token is invalid or repeated."));
                }
                page_token = std::move(next);
            }
            if (!finished) {
                return abort_with(Error(core::ErrorCode::kResourceBusy, "Directory exceeded the maximum page count."));
            }
            auto after_walk = source_.Stat(directory_id);
            if (!after_walk.ok()) return abort_with(after_walk.error());
            if (!SameEntry(directory.entry, after_walk.value())) {
                return abort_with(Error(core::ErrorCode::kPreconditionFailed,
                    "Directory changed while its descendants were being backed up."));
            }
        }
    }

    if (manifest.entries.empty()) {
        return abort_with(Error(core::ErrorCode::kPreconditionFailed, "No file entries were collected."));
    }
    auto committed = archive_.Commit(transaction.value(), manifest);
    if (!committed.ok()) {
        // A post-publication durability/reference error is not an ordinary
        // staging failure. Commit may already have atomically published the
        // archive and removed its live transaction record; do not disguise
        // that state by calling Abort on an unknown transaction.
        if (committed.error().code == core::ErrorCode::kRecoveryRequired ||
            committed.error().partial_state_possible)
            return core::Result<std::string>::Failure(committed.error());
        return abort_with(committed.error());
    }
    if (committed.value().empty() || committed.value().size() > 1024) {
        return core::Result<std::string>::Failure(
            {core::ErrorCode::kRecoveryRequired,
             "File backup may have committed, but archive reference is invalid.",
             "file-backup", false, true});
    }
    return committed;
}

}  // namespace adamz::backup
