# Adamz Security — Authorization Registry 0.2

The authorization registry stores approval grants in memory and enforces:
- non-empty, exact operation scope;
- a mandatory injected `ITrustedUserPresenceVerifier`;
- one-time, scope-bound local evidence verification before grant creation;
- caller, operation type, target and parameter-fingerprint binding;
- expiry checked at grant creation and consumption using a mandatory injected trusted monotonic clock; callers cannot supply or roll back the time used for validation;
- one-time grant consumption;
- explicit revocation;
- deny-on-mismatch behavior.

## Trusted local presence boundary

The former caller-supplied boolean assertion has been removed. `RegisterApproval` now requires an opaque evidence reference and a trusted verifier implementation. The verifier must validate that the evidence was created by the trusted local recovery UI, is bound to the exact operation shown to the user, has not been replayed, and is consumed during verification. The registry fails closed if verification fails.

The verifier is an interface only. There is not yet a production TWRP confirmation provider, cryptographic evidence format, hardware-backed authentication provider, or production composition root. A mock verifier is used only in host tests. The interface is not itself proof of secure user presence.

## Remaining production requirements

This is not yet a production authorization system. Approval references are still supplied by the caller and grants remain in memory. Before production, add cryptographically strong opaque reference generation, a production-qualified monotonic clock/rollback policy, a reviewed TWRP local-confirmation provider, durable protected grant/audit storage where appropriate, process isolation, and adversarial/replay/concurrency tests. The current clock is an injected interface and is only as trustworthy as its platform implementation. Never accept approval evidence from plugins, remote clients, or untrusted UI messages.

## Structured audit log 0.1

`SecurityAuditLog` emits bounded, sequenced metadata events to an injected append-only sink. It propagates sink failure and advances its sequence only after a successful append. The event schema intentionally excludes free-form payloads. Callers must use opaque references and stable reason codes; credentials, tokens, keys and file contents must never be logged.

This is not a durable or tamper-evident audit implementation. The sink, trusted clock, protected storage, integrity chaining/signing, retention policy and recovery after interrupted writes remain platform integrations requiring review.


## Partition-backup approval scope hardening

`AuthorizationBackupCreateApprovalGate` constructs a versioned, length-prefixed
request encoding and fingerprints the verified hardware ID, catalog generation,
destination reference and ordered, duplicate-free partition selection with the
injected SHA-256 provider. The registry compares caller, operation, destination
target and fingerprint, consumes a grant once, and checks expiry against the
injected monotonic clock. Mismatched attempts do not consume the still-valid
grant; replay and expired grants are rejected. Exceptions from the digest,
trusted-presence verifier and monotonic clock boundaries are converted to
fail-closed errors. Duplicate grant references are rejected before invoking
trusted-presence verification (with a second check after verification for races).

The host approval-gate test uses a deterministic non-cryptographic fake digest
only to test scope-binding behavior; production must use the existing vetted
BoringSSL SHA-256 provider. No production TWRP local-confirmation provider,
trusted evidence format, secure opaque-reference generator, or recovery
composition wiring exists yet. Consequently partition backup creation remains
disabled and this source integration must not be described as production
authorization or hardware-tested.
