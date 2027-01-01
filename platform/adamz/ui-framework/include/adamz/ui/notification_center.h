#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "adamz/core/types.h"

namespace adamz::ui {

constexpr std::size_t kMaxNotifications = 256;

enum class NotificationSeverity {
    kInfo,
    kSuccess,
    kWarning,
    kError,
};

struct NotificationItem {
    std::uint64_t id{0};
    std::uint64_t timestamp_unix_seconds{0};
    NotificationSeverity severity{NotificationSeverity::kInfo};
    std::string source;
    std::string title;
    std::string message;
    bool read{false};
    bool dismissed{false};
};

class INotificationStore {
public:
    virtual ~INotificationStore() = default;
    virtual core::Result<std::vector<NotificationItem>> Load() = 0;
    virtual core::Result<bool> Save(const std::vector<NotificationItem>& items) = 0;
};

const char* NotificationSeverityToString(NotificationSeverity severity) noexcept;

// Thread-safe, bounded notification center supporting persistent notifications,
// warnings, operation outcomes, read/dismiss state, and history filtering.
class NotificationCenter final {
public:
    explicit NotificationCenter(std::size_t max_items = kMaxNotifications,
                                INotificationStore* store = nullptr);

    core::Result<bool> Initialize();
    core::Result<NotificationItem> Post(NotificationSeverity severity,
                                        const std::string& source,
                                        const std::string& title,
                                        const std::string& message,
                                        std::uint64_t timestamp_unix_seconds);
    core::Result<bool> MarkRead(std::uint64_t id);
    core::Result<bool> Dismiss(std::uint64_t id);
    std::vector<NotificationItem> List(bool include_dismissed = false,
                                       std::optional<NotificationSeverity> severity = std::nullopt) const;
    std::size_t UnreadCount() const;
    core::Result<bool> ClearDismissed();

private:
    std::size_t max_items_;
    INotificationStore* store_;
    mutable std::mutex mutex_;
    std::uint64_t next_id_{1};
    std::vector<NotificationItem> items_;
};

// Crash-safe, owner-only POSIX notification store (mode 0600, FNV-1a checksum, atomic rename).
class PosixNotificationStore final : public INotificationStore {
public:
    explicit PosixNotificationStore(std::string path);

    core::Result<std::vector<NotificationItem>> Load() override;
    core::Result<bool> Save(const std::vector<NotificationItem>& items) override;

private:
    std::string path_;
};

}  // namespace adamz::ui
