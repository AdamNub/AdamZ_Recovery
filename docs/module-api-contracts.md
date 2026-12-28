# Adamz Recovery Module API Contracts

Status: interface specification v1.0; no implementation claim.

This document defines language-neutral contracts. Concrete C++/Rust/Java types are selected after the chosen TWRP baseline and build constraints are validated.

## 1. Contract principles

- Typed request/response objects; no shell-command strings as the public API.
- Stable error codes and structured diagnostics.
- Explicit capability checks before privileged work.
- Caller identity and authorization context are mandatory for destructive operations.
- Long-running operations expose operation IDs and progress events.
- APIs never expose raw file descriptors or unrestricted block paths to UI/plugins.
- Version every public plugin-facing contract.
- Timeouts, cancellation support, and idempotency are specified per method.

## 2. Core interfaces

### IModule
- `moduleId()`
- `moduleVersion()`
- `requiredCoreApi()`
- `declaredCapabilities()`
- `initialize(CoreServices)`
- `start()`
- `stop(ShutdownReason)`
- `health()`

### ICapabilityRegistry
- `query(CapabilityId)`
- `listForDevice()`
- `subscribe(CapabilityChanged)`

Capability result: status, evidence reference, validation timestamp, provider ID, and limitations. Status is supported-tested, supported-untested, unsupported, or unknown.

### IOperationCoordinator
- `submit(OperationRequest)`
- `get(OperationId)`
- `subscribe(OperationId, ProgressListener)`
- `requestCancel(OperationId)`
- `listRecent(CallerScope)`

OperationRequest includes type, target, parameters, required capabilities, caller, authorization reference, idempotency key where applicable, and user-visible summary. Coordinator performs validation and routes to the Recovery Bridge.

### IAuthorizationService
- `evaluate(AuthorizationRequest)`
- `issueApproval(ApprovalChallenge, UserPresenceEvidence)`
- `validate(AuthorizationReference, OperationRequest)`
- `revoke(AuthorizationReference)`

Approvals are scoped to operation type, target, parameters, and expiry. A confirmation for one target cannot authorize a different target.

### IRecoveryBridge
- `queryDeviceIdentity()`
- `queryPartitions()`
- `queryCapabilities()`
- `mount(MountRequest)`
- `unmount(UnmountRequest)`
- `install(InstallRequest)`
- `backup(BackupRequest)`
- `restore(RestoreRequest)`
- `wipe(WipeRequest)`
- `reboot(RebootRequest)`
- `getOperationStatus(OperationId)`

All write operations require preflight evidence and authorization. The bridge returns normalized results and never trusts UI-supplied partition paths without resolving them against the verified device profile.

### IStorageService
- `enumerateVolumes()`
- `browse(StorageLocation, Query)`
- `stat(StorageObject)`
- `copy(CopyRequest)`
- `move(MoveRequest)`
- `delete(DeleteRequest)`
- `createDirectory(CreateDirectoryRequest)`
- `calculateDigest(StorageObject, AlgorithmId)`

Destructive file operations require scoped authorization. Paths are normalized and checked against mount boundaries.

### IBackupService
- `createBackup(BackupPlan)`
- `inspectBackup(BackupReference)`
- `verifyBackup(BackupReference)`
- `restoreBackup(RestorePlan)`
- `exportBackup(BackupReference, Destination)`
- `importBackup(Source)`

Backup format must include versioned authenticated metadata, content inventory, partition/device identity constraints, integrity data, and encryption metadata where enabled. Cryptographic suite and key-derivation parameters require a separate reviewed security specification before implementation.

### IUpdateService
- `checkForUpdates(UpdateChannel)`
- `inspectPackage(PackageReference)`
- `verifyPackage(PackageReference, TrustPolicy)`
- `prepareInstall(UpdatePlan)`
- `installApproved(UpdatePlan, AuthorizationReference)`
- `queryRollbackCapability()`

No silent update installation. Signature, compatibility, anti-rollback policy, and target identity are checked before writing.

### INetworkProvider
- `capabilities()`
- `connect(NetworkProfile)`
- `disconnect(SessionId)`
- `request(TransportRequest)`

Network is optional and never a dependency of local recovery workflows.

### IRemoteSessionService
- `pair(PairingChallenge)`
- `authenticate(RemoteCredential)`
- `requestSession(SessionScope)`
- `revokeSession(SessionId)`
- `submitRemoteRequest(SessionId, RemoteOperation)`

Remote sessions are time-limited and scoped. Destructive remote operations require local approval unless a future, separately reviewed policy explicitly changes that behavior.

### IPluginBroker
- `validateManifest(PluginManifest)`
- `install(PluginPackage)`
- `grant(PluginId, CapabilitySet)`
- `revoke(PluginId, CapabilitySet)`
- `invoke(PluginId, PluginRequest)`
- `uninstall(PluginId)`

Plugins call brokered capabilities only. No direct raw partition, recovery engine, secret-store, or unrestricted shell access.

## 3. Common result model

Every method returns either:
- Success: typed payload, operation ID if asynchronous, warnings, evidence references.
- Failure: stable error code, safe user-facing message, diagnostic reference, retryability, and whether partial state may exist.

Required error families:
- INVALID_ARGUMENT
- UNSUPPORTED_CAPABILITY
- UNKNOWN_CAPABILITY
- DEVICE_IDENTITY_MISMATCH
- AUTHORIZATION_REQUIRED
- AUTHORIZATION_EXPIRED
- POLICY_DENIED
- TARGET_NOT_FOUND
- PRECONDITION_FAILED
- RESOURCE_BUSY
- INTEGRITY_FAILURE
- SIGNATURE_INVALID
- STORAGE_FULL
- IO_FAILURE
- TIMEOUT
- CANCELLED
- PARTIAL_COMPLETION
- RECOVERY_REQUIRED
- INTERNAL_ERROR

## 4. Event model

Events are typed and correlated by operation ID:
- OperationCreated
- PreflightStarted / PreflightCompleted
- ApprovalRequired / ApprovalGranted / ApprovalDenied
- OperationStarted
- ProgressUpdated
- VerificationStarted / VerificationCompleted
- OperationSucceeded / OperationFailed / OperationCancelled
- CapabilityChanged
- ModuleHealthChanged
- SecurityEventRecorded

Sensitive data, secrets, raw keys, and full credential-bearing URLs must never appear in event payloads or logs.

## 5. Threading and lifecycle

- UI calls are asynchronous and must not block the render/input thread.
- Recovery operations are serialized where they contend for partitions or shared resources.
- Read-only inspection may run concurrently only when the adapter declares it safe.
- A process restart must recover operation state from durable, non-secret metadata.
- A service shutdown must not abandon a destructive operation without recording its state.

## 6. Compatibility

The plugin-facing API has an explicit major/minor version. Minor versions add optional methods or fields; major versions may break compatibility and require plugin migration. Core internal interfaces are tied to a platform release and have explicit migration notes.
