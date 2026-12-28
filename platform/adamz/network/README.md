# Network service 0.1

The optional NetworkService orchestrates registered transport providers, aggregates namespaced transport capabilities, and tracks provider-owned sessions. Provider profile references are opaque and bounded; credentials and secret values are never accepted by this API or returned in session reports. Provider failures are propagated, malformed or duplicate sessions are rejected, and failed disconnects remain tracked for retry.

This is an in-memory orchestration layer only. It does not implement Wi-Fi, Ethernet, USB networking, captive portal handling, cloud storage, credential persistence, encrypted secret storage, transfer queues, or concrete transports. Providers must own their connection lifecycle and secret handling. Network remains optional; core recovery operations must work offline.
