# Adamz Plugin SDK

The plugin SDK is a capability-oriented extension contract, not an unrestricted native-code interface.

Plugins must declare identity, publisher, version, minimum Core API, package digest, and requested capabilities. The platform validates compatibility and package authenticity before installation. Grants are explicit, revocable, and limited to the declared capabilities.

Plugins do not receive:
- raw block-device paths or file descriptors;
- direct TWRP or Recovery Bridge implementation access;
- secret-store internals or plaintext provider credentials;
- unrestricted root shell;
- authority to grant permissions to themselves.

The manifest and runtime contracts are in `platform/adamz/plugin-runtime/include/adamz/plugins/`. `PluginRuntime` validates bounded identity/version fields, Core API compatibility, the declared capability allowlist, verifier-issued signature evidence, and explicit local permission consent. It supports start/stop/revoke through an injected sandbox host; it does not load code itself.

A production plugin runtime still requires a reviewed sandbox/isolation strategy, signed package format, parser hardening, resource limits, lifecycle supervision, and security tests. Do not load third-party executable code until those controls exist.
