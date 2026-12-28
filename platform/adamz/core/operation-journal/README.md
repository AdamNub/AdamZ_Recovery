# Operation Journal 0.1

The initial journal is an append-only, thread-safe in-memory event store intended for host integration, UI history prototyping and deterministic tests.

Each event records a global sequence, timestamp, operation ID, actor ID, event type, lifecycle state, short summary and diagnostic code. The API supports appending, reading one operation's history, reading all events and checking contiguous sequence numbering.

## Data minimization

Do not place passwords, tokens, private keys, raw block paths, full command lines, backup contents or personal data in journal summaries. Store bounded summaries and stable diagnostic codes only.

## Not production persistence

This implementation is not durable, encrypted or tamper-evident. It does not survive process restart and its sequence check only detects in-memory gaps/duplicates; it is not a cryptographic integrity proof. A production adapter must define atomic append, fsync semantics, bounded rotation, authenticated integrity, corruption recovery, storage-full behavior and privacy-safe export before it is used for recovery audit.
