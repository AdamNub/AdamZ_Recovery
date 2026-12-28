# Adamz Recovery Dependency and Trust Graph

Status: architecture baseline v1.0.

## 1. Allowed dependency direction

```text
                Adamz UI
                   |
                   v
               Adamz Core <---------- Developer Studio
              /    |    \
             v     v     v
         Security  Services  Plugin Broker
             \      |       /
              \     v      /
               Recovery Bridge
                      |
                      v
                TWRP Foundation
                      |
                      v
              Device Adaptation
                      |
                      v
             Kernel / Hardware
```

This diagram is conceptual. Actual dependencies are defined by the contracts in module-api-contracts.md.

## 2. Forbidden dependencies

- UI → TWRP internals: forbidden.
- UI → raw block devices: forbidden.
- Plugin → Recovery Bridge privileged implementation: forbidden.
- Plugin → secret storage internals: forbidden.
- Cloud provider → direct partition operations: forbidden.
- Remote client → direct shell or raw device access: forbidden.
- Update downloader → direct flash operation: forbidden.
- Device adapter → UI implementation: forbidden.
- TWRP upstream → Adamz UI or optional service: forbidden.

## 3. Trusted computing base

The trusted computing base is intentionally small:
1. Boot chain and kernel supplied by device.
2. TWRP recovery engine and required upstream components.
3. Adamz Recovery Bridge.
4. Adamz Security policy/authorization enforcement.
5. Minimal Core operation coordinator.

UI, plugins, network providers, cloud transports, and remote clients are not trusted to authorize or execute privileged writes.

## 4. Privilege model

Capabilities are granted by a broker and scoped to an operation. Example capability names:
- device.identity.read
- partition.metadata.read
- partition.mount
- package.install
- backup.create
- backup.restore
- partition.wipe
- update.verify
- update.install
- network.connect
- cloud.read
- cloud.write
- remote.session.request
- plugin.manage
- developer.device.write

High-risk capabilities require explicit user approval, are time-limited, and are bound to target and parameters. A plugin cannot grant capabilities to itself.

## 5. Data-flow rules

- Secrets are passed by opaque handles, not plaintext strings, wherever possible.
- Logs redact credentials, key material, pairing secrets, and sensitive file names when configured.
- Cloud credentials are not shared between providers.
- Backup metadata exposes only the minimum needed to list and verify a backup.
- Remote sessions are authenticated, scoped, revocable, and auditable.
- Network loss cannot interrupt local-only recovery tasks unless the task itself is a network transfer.
- Update payloads are verified before installation; download completion is not proof of authenticity.

## 6. Failure containment

- Plugin crash: terminate plugin, retain Core and recovery engine.
- UI crash: retain operation state; show safe recovery status after restart.
- Network failure: abort/mark transfer incomplete; never start a flash from an incomplete payload.
- Update verification failure: reject package.
- Adapter uncertainty: disable affected capability.
- Recovery bridge fault: stop new destructive operations and mark any in-flight operation state as requiring inspection.
- Core failure: fail closed for new writes; do not bypass authorization.

## 7. Threat-model review gates

Before implementation of each subsystem, review:
- attacker-controlled inputs;
- privilege boundary;
- secrets and sensitive data;
- persistent state and rollback;
- network/remote exposure;
- denial-of-service and resource exhaustion;
- partial-write and power-loss behavior;
- auditability and recovery path.
