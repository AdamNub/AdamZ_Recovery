# Adamz Developer Studio Foundation

Developer Studio 0.1 defines a workspace-bound task submission API for a separately managed PC or build server.

Supported task kinds are device-tree validation, boot-image build, test execution and diagnostic collection. Requests bind a task to a registered workspace and use bounded opaque input references. Command strings and arbitrary shell execution are not part of the API. The backend owns source checkout, build tools, resource limits, logs, artifacts and job supervision.

The recovery device is not expected to compile Android. Studio is an optional developer feature; inspection and core recovery functions must remain available offline without a PC connection.

Not implemented: desktop UI, source browser/editor, device-tree/partition editors, boot/kernel image tooling, remote transport, authenticated build agents, artifact signing, build cache, job persistence, cancellation and PC-side backend. The current implementation validates and submits metadata only through an injected backend.
