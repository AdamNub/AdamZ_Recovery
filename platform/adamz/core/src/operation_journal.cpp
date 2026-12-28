#include "adamz/core/operation_journal.h"

#include <limits>
#include <utility>

namespace adamz::core {
namespace {
Error JournalError(ErrorCode code, const std::string& message) {
    return Error{code, message, "", false, false};
}
}  // namespace

bool OperationJournal::IsValidEvent(const OperationJournalEvent& event) {
    return !event.operation_id.empty() &&
           !event.actor_id.empty() &&
           !event.event_type.empty() &&
           event.timestamp_unix_seconds != 0 &&
           event.summary.size() <= 1024 &&
           event.diagnostic_code.size() <= 128;
}

Result<OperationJournalEvent> OperationJournal::Append(
    OperationJournalEvent event) {
    if (!IsValidEvent(event)) {
        return Result<OperationJournalEvent>::Failure(
            JournalError(ErrorCode::kInvalidArgument,
                         "Journal event is missing required fields or exceeds size limits."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto previous = last_timestamp_by_operation_.find(event.operation_id);
    if (previous != last_timestamp_by_operation_.end() &&
        event.timestamp_unix_seconds < previous->second) {
        return Result<OperationJournalEvent>::Failure(
            JournalError(ErrorCode::kInvalidArgument,
                         "Journal timestamps must not move backwards per operation."));
    }

    if (next_sequence_ == std::numeric_limits<std::uint64_t>::max()) {
        return Result<OperationJournalEvent>::Failure(
            JournalError(ErrorCode::kStorageFull,
                         "Journal sequence space is exhausted."));
    }
    event.sequence = next_sequence_++;
    last_timestamp_by_operation_[event.operation_id] =
        event.timestamp_unix_seconds;
    events_.push_back(event);
    return Result<OperationJournalEvent>::Success(std::move(event));
}

Result<std::vector<OperationJournalEvent>> OperationJournal::ReadOperation(
    const OperationId& operation_id) const {
    if (operation_id.empty()) {
        return Result<std::vector<OperationJournalEvent>>::Failure(
            JournalError(ErrorCode::kInvalidArgument,
                         "Operation ID is required."));
    }

    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<OperationJournalEvent> matching;
    for (const auto& event : events_) {
        if (event.operation_id == operation_id) matching.push_back(event);
    }
    return Result<std::vector<OperationJournalEvent>>::Success(
        std::move(matching));
}

std::vector<OperationJournalEvent> OperationJournal::ReadAll() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return events_;
}

JournalIntegrityReport OperationJournal::VerifySequence() const {
    std::lock_guard<std::mutex> lock(mutex_);
    JournalIntegrityReport report{};
    report.event_count = static_cast<std::uint64_t>(events_.size());
    if (events_.empty()) {
        report.valid = true;
        report.detail = "Journal is empty.";
        return report;
    }

    report.first_sequence = events_.front().sequence;
    report.last_sequence = events_.back().sequence;
    std::uint64_t expected = 1;
    for (const auto& event : events_) {
        if (event.sequence != expected++) {
            report.valid = false;
            report.detail = "Journal sequence contains a gap or duplicate.";
            return report;
        }
    }
    report.valid = true;
    report.detail = "In-memory sequence is contiguous.";
    return report;
}

}  // namespace adamz::core
