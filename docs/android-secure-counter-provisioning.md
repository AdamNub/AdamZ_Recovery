# Android Secure Counter Provisioning Lifecycle 0.1

## Purpose

AndroidSecureCounterProvisioning is the lifecycle orchestrator between signed provider qualification and the platform secure-counter provisioning service. It does not implement hardware storage, secure-element commands, TEE calls, authorization, or a software fallback.

## Provider contract

The injected IAndroidSecureCounterProvisioningService must expose a state record and an atomic ProvisionOnce operation. The provider, not this library, must guarantee that the provider identity/version/security domain and initial counter are committed as one protected record; competing callers cannot initialize twice; the counter cannot be reset or decreased; and the state survives the reboot/reflash/reset scenarios claimed by its security qualification.

The only accepted initial state is explicitly kUnprovisioned with counter zero and empty provider-binding fields. Provisioning requests the transition from counter zero to one. A provisioned record is accepted only when provider ID, exact version, security domain and nonzero counter match policy. Locked, corrupt, unsupported, malformed and mismatched states fail closed.

## Interrupted provisioning

The provider call's return value is not treated as the final source of truth. The manager always re-inspects state after an attempt. If the provider committed successfully but the reply was lost, a matching provisioned record is accepted. If the record remains unprovisioned, the operation fails. Existing provisioned counters are never reset or reinitialized.

## Authorization boundary

EnsureProvisioned is not an authorization gate. Its caller must submit initial provisioning as an explicit, user-approved operation through Adamz Recovery's central operation coordinator. It must not be exposed as an unauthenticated startup convenience or silently run during boot.

## Security limitations

- Signed qualification evidence authenticates a provider claim; it does not prove that the currently injected service instance is that provider.
- The provider interface is only a contract. No real TEE, StrongBox, RPMB or secure-element implementation is included.
- The fake service tests verify orchestration behavior, not hardware guarantees, atomicity, rollback resistance, or cryptographic qualification.
- The lifecycle manager does not bind a root signing key to the secure counter record. That binding requires a separately reviewed provisioning ceremony and key lifecycle design.
- No counter reset, clear, decrement, migration or recovery override API is provided.

Do not enable trust-store security decisions on this adapter until a product-specific provider is independently reviewed, securely bound, provisioned and tested against the declared physical and software attack model.
