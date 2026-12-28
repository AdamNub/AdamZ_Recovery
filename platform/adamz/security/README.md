# Adamz Security — Authorization Registry 0.1

The initial authorization registry stores approval grants in memory and enforces:
- non-empty, exact operation scope;
- trusted local user-presence assertion before grant registration;
- caller, operation type, target and parameter-fingerprint binding;
- expiry;
- one-time consumption;
- explicit revocation;
- deny-on-mismatch behavior.

## Important limitations

This is not yet a production authorization system. It does not authenticate the user, generate unpredictable approval references, persist grants securely, protect against a compromised process, or provide hardware-backed user presence. The boolean user-presence input must only be supplied by a future trusted local confirmation component. Never accept it from plugins, remote clients, or untrusted UI messages.

Before production, integrate a reviewed trusted confirmation path, cryptographically strong opaque references, monotonic/rollback-aware time handling, durable audit records, process isolation where available, and adversarial tests.
