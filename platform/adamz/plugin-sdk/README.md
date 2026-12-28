# Adamz Plugin SDK

The plugin SDK is a capability-oriented extension contract, not an unrestricted native-code interface.

Plugins must declare identity, publisher, version, minimum Core API, package digest, and requested capabilities. The platform validates compatibility and package authenticity before installation. Grants are explicit, revocable, and limited to the declared capabilities.

Plugins do not receive:
- raw block-device paths or file descriptors;
- direct TWRP or Recovery Bridge implementation access;
- secret-store internals or plaintext provider credentials;
- unrestricted root shell;
- authority to grant permissions to themselves.

The initial C++ manifest contract is in `platform/adamz/plugin-runtime/include/adamz/plugins/plugin_manifest.h`.

A production plugin runtime still requires a reviewed sandbox/isolation strategy, signed package format, parser hardening, resource limits, lifecycle supervision, and security tests. Do not load third-party executable code until those controls exist.
