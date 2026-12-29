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
