# Adamz Remote Management and PC Bridge 0.1

The remote module provides a fail-closed session policy manager. Pairing delegates challenge authentication to an injected authenticator and requires explicit local approval before creating a session. Pairing grants a short-lived, read-only default scope. Additional scopes require local approval and are limited to a one-hour maximum lifetime.

Sessions are bound to a peer identity, expire, and can be revoked. Each command is checked against the session's explicit operation allowlist. Unknown operations are rejected. Standing destructive authority cannot be granted to a remote session; a destructive command requires a separate local approval callback at command time.

The manager is not a transport or a complete PC Bridge. It does not implement cryptographic pairing, TLS/Noise transport encryption, replay-resistant wire framing, device discovery, QR codes, persistent peer keys, durable audit logging, file transfer, remote shell, or command execution. Those capabilities require separately reviewed adapters and must not bypass the operation coordinator, verified-device preflight, scoped authorization or local-presence requirements.

No network listener is opened by this module. Remote access is optional; all local recovery workflows remain available offline. The injected authenticator, local consent UI, secure key storage, clock and audit sink must be qualified before production use.


## Local recovery terminal and transport state controllers

The local terminal policy now permits only fixed-form read-only inspection commands (uname -a, date, id, pwd, free, uptime) and local help/clear built-ins. Arbitrary path arguments and every elevated command are disabled; mutations must use typed, authorization-bound workflows. The ADB sideload controller bounds package size and requires the verification state before successful completion. MTP rejects unknown access modes and concurrent enable attempts. These are policy/state controllers only: they do not implement adbd, an MTP daemon, package verification, or a production transport. Do not expose the controls as production-ready until the adapters are integrated and qualified.
