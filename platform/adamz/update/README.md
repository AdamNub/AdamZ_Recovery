# Update preflight 0.1

This module validates an update candidate supplied by an Update Center provider. It requires a verified device identity and current catalog generation, exact hardware-family match, strict three-part numeric version advancement, and verifier evidence bound to the candidate digest and declared signer key.

The result always requires explicit user approval and always sets `installation_permitted=false`. This is not an update checker or downloader: network discovery, repository metadata authentication, package download, byte hashing, signer-root/revocation policy, durable anti-rollback anchoring, authorization consumption, installation, post-install verification and rollback are not implemented. The injected verifier is a trust boundary, not a production implementation.
