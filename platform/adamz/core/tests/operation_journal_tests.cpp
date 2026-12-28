#include <cassert>

#include "adamz/core/operation_journal.h"

int main() {
    adamz::core::OperationJournal journal;
    using adamz::core::OperationJournalEvent;
    using adamz::core::OperationState;

    auto first = journal.Append(OperationJournalEvent{
        0, 100, "op-a", "ui.install", "created",
        OperationState::kCreated, "Operation created", ""});
    assert(first.ok());
    assert(first.value().sequence == 1);

    auto second = journal.Append(OperationJournalEvent{
        0, 101, "op-a", "core.coordinator", "preflight",
        OperationState::kPreflight, "Preflight started", ""});
    assert(second.ok());
    assert(second.value().sequence == 2);

    auto other = journal.Append(OperationJournalEvent{
        0, 99, "op-b", "ui.backup", "created",
        OperationState::kCreated, "Another operation", ""});
    assert(other.ok());
    assert(other.value().sequence == 3);

    auto history = journal.ReadOperation("op-a");
    assert(history.ok());
    assert(history.value().size() == 2);
    assert(history.value()[0].sequence == 1);
    assert(history.value()[1].state == OperationState::kPreflight);

    auto backwards = journal.Append(OperationJournalEvent{
        0, 100, "op-a", "core.monitor", "running",
        OperationState::kRunning, "Clock rollback test", ""});
    assert(!backwards.ok());

    auto invalid = journal.Append(OperationJournalEvent{
        0, 200, "", "ui.install", "created",
        OperationState::kCreated, "Missing operation ID", ""});
    assert(!invalid.ok());

    auto integrity = journal.VerifySequence();
    assert(integrity.valid);
    assert(integrity.event_count == 3);
    assert(integrity.first_sequence == 1);
    assert(integrity.last_sequence == 3);

    const auto all = journal.ReadAll();
    assert(all.size() == 3);
    return 0;
}
