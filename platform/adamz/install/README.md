# Install preflight 0.1

This module validates update package metadata before an installation workflow may be offered. It requires a verified device snapshot, hardware-ID compatibility, package digest/signature evidence from an injected verifier, valid unique payload metadata, target partition capacity and safe inactive-slot selection.

This is deliberately **not an installer**. It does not parse untrusted package bytes, compute package or payload hashes, mount archives, write partitions, consume user approval, change boot slots, or provide rollback. The signature verifier is a trust boundary and must be implemented with a qualified package parser, pinned signing roots, revocation policy and cryptographic provider. All output has `writes_permitted=false` until a separately reviewed writer, authorization integration, post-write verification and recovery strategy exist.
