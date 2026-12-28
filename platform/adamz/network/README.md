# Network service 0.1

The optional NetworkService orchestrates registered transport providers, aggregates namespaced transport capabilities, and tracks provider-owned sessions. Provider profile references are opaque and bounded; credentials and secret values are never accepted by this API or returned in session reports. Provider failures are propagated, malformed or duplicate sessions are rejected, and failed disconnects remain tracked for retry.

This is an in-memory orchestration layer only. It does not implement Wi-Fi, Ethernet, USB networking, captive portal handling, cloud storage, credential persistence, encrypted secret storage, transfer queues, or concrete transports. Providers must own their connection lifecycle and secret handling. Network remains optional; core recovery operations must work offline.


## Cloud transfer engine 0.1

The CloudTransferEngine registers cloud-storage adapters and queues bounded upload/download jobs using opaque account, session, local-object and remote-object references. It advances a job one provider-delegated chunk per Step call, tracks byte progress and attempts, supports pause/resume/retry/cancel, and requires the provider's final SHA-256 digest to match the expected digest before marking a transfer complete.

The engine rejects malformed identifiers, path-like separators, invalid digest shape, zero/oversized chunks, unsupported transfer direction, out-of-range progress and digest mismatch. Credentials are never passed through the engine. Provider adapters own authentication, token refresh, remote API calls, local I/O, chunk persistence and server-side resumability. Transfer state is in-memory and is lost on process restart; durable journaling is a later requirement.

This is not yet a production cloud client. No rclone, Google Drive, Dropbox, OneDrive, WebDAV, SFTP/SSH, SMB, USB/OTG or PC Bridge adapter is implemented. Browse/listing, delete, synchronization, durable queue recovery, encryption/Vault integration, trusted digest computation, and user authorization for remote mutation remain pending. Delete is deliberately not exposed by this engine.
