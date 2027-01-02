#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::install {

constexpr std::size_t kMaxInstallHistoryEntries = 512;
constexpr std::size_t kDefaultInstallHistoryEntries = 256;
constexpr std::size_t kMaxInstallHistoryQueryTextLength = 128;
constexpr std::size_t kMaxInstallHistoryExportBytes = 256 * 1024;

enum class InstallHistoryOutcome {
    kSucceeded,
    kFailed,
    kCancelled,
    kPartial,
    kVerificationFailed,
    kRecoveryRequired,
};

struct InstallHistoryEntry {
    std::uint64_t sequence{0};  // Assigned monotonically by InstallHistoryService.
    std::uint64_t timestamp_unix_seconds{0};
    std::string package_id;
    std::string package_sha256;
    std::string signer_key_id;
    std::string target_slot;
    std::string hardware_id;
    std::uint64_t payload_bytes{0};
    InstallHistoryOutcome outcome{InstallHistoryOutcome::kFailed};
    std::string summary;
};

struct InstallHistoryQuery {
    std::optional<InstallHistoryOutcome> outcome;
    std::optional<std::string> package_id;
    std::optional<std::string> hardware_id;
    std::optional<std::string> target_slot;
    std::optional<std::uint64_t> min_timestamp_unix_seconds;
    std::optional<std::uint64_t> max_timestamp_unix_seconds;
    std::string text_contains;
    std::size_t limit{100};
    bool newest_first{true};
};

// Persistence boundary for installation history records.
// Implementations must preserve atomicity and reject tampered or unsafe files.
class IInstallHistoryStore {
public:
    virtual ~IInstallHistoryStore() = default;
    virtual core::Result<std::vector<InstallHistoryEntry>> Load() = 0;
    virtual core::Result<bool> Save(const std::vector<InstallHistoryEntry>& entries) = 0;
};

const char* OutcomeToString(InstallHistoryOutcome outcome) noexcept;

// Validates an entry's metadata fields (ignoring sequence, which is service-assigned
// unless validate_sequence is true).
core::Result<bool> ValidateInstallHistoryEntry(const InstallHistoryEntry& entry,
                                               bool validate_sequence = false);

// Serializes bounded history records to JSON with control-character escaping.
core::Result<std::string> ExportInstallHistoryJson(
    const std::vector<InstallHistoryEntry>& entries,
    std::size_t max_bytes = kMaxInstallHistoryExportBytes);

// Thread-safe, bounded installation history tracker.
// This service records package metadata and results only; it never opens packages,
// modifies partitions, or grants install authorization.
class InstallHistoryService final {
public:
    explicit InstallHistoryService(std::size_t max_entries = kDefaultInstallHistoryEntries,
                                   IInstallHistoryStore* store = nullptr);

    // Loads persisted entries from the injected store (if any).
    // If no store is configured, succeeds immediately.
    core::Result<bool> Initialize();

    // Validates, assigns the next monotonic sequence number, applies oldest-first
    // retention, and persists before updating in-memory state.
    core::Result<InstallHistoryEntry> Record(InstallHistoryEntry entry);

    core::Result<std::vector<InstallHistoryEntry>> Query(
        const InstallHistoryQuery& query = {}) const;

    std::optional<InstallHistoryEntry> Latest() const;
    std::size_t Size() const;
    std::size_t MaxEntries() const noexcept { return max_entries_; }

    // Clears history entries and persists the empty list if a store is configured.
    core::Result<bool> Clear();

private:
    std::size_t max_entries_;
    IInstallHistoryStore* store_;
    mutable std::mutex mutex_;
    std::vector<InstallHistoryEntry> entries_;
    std::uint64_t next_sequence_{1};
};

// Crash-safe, owner-only POSIX file backend for installation history.
// Uses no-follow opens, regular single-link file verification, mode-0600 permissions,
// FNV-1a integrity verification, fsync, and atomic rename.
class PosixInstallHistoryStore final : public IInstallHistoryStore {
public:
    explicit PosixInstallHistoryStore(std::string path);

    core::Result<std::vector<InstallHistoryEntry>> Load() override;
    core::Result<bool> Save(const std::vector<InstallHistoryEntry>& entries) override;
    const std::string& Path() const noexcept { return path_; }

private:
    std::string path_;
};

}  // namespace adamz::install
