# Adamz Backup

Backup contracts and preflight validation for the universal recovery platform.

## Backup and restore preflight 0.1

`BackupPreflightValidator` validates metadata before a future backup or restore implementation is allowed to proceed:

- Requires a verified device identity and nonzero partition-catalog generation.
- Validates a bounded opaque destination reference and unique known partition selections.
- Calculates expected partition bytes with overflow checks.
- Requires manifest format version 1, matching hardware identity, UTC timestamp shape, unique partition entries, nonzero item sizes and 64-character hexadecimal SHA-256 digest fields.
- Restore preflight requires an integrity-verification success input and exact target partition-size matches.
- The initial restore path is same-device only; cross-device restore is deliberately not admitted.

This module does not read partition data, create archives, compute or verify digests, consume authorization, or write/restore partitions. The integrity boolean is an interface precondition, not proof; a future trusted backup verifier must supply it. Encrypted backup/restore is denied until the Adamz Vault cryptographic format, KDF, key wrapping and recovery-key design are independently reviewed and implemented.

Host tests are registered with CMake/CTest; a recovery Soong test target is also declared. Neither declaration by itself proves an Android Soong build or device test.
