# Security Model for Encrypted Reporting Pipeline (`/components/reporting`)

This component implements the shared client, encryption, compression, storage,
health, and wire-protocol libraries for Chromium's Encrypted Reporting Pipeline
(ERP), which queues and uploads enterprise telemetry and security events. In
Chromium, ERP runs in the unsandboxed Chrome and Ash Browser processes and
exchanges synced wire-protocol protobufs over D-Bus with the ChromeOS
`missived` system daemon. Its core security invariant is authenticating
server-supplied public encryption keys with a pinned Ed25519 verification key
and encrypting each record with a fresh ephemeral X25519 keypair and
ChaCha20-Poly1305 AEAD before persistence or upload (except for the local-only
`LOG_UPLOAD` plaintext copy stripped prior to upload), while invoking optional
caller-supplied policy checks and attaching caller-supplied DM tokens. See
[README.md](/components/reporting/README.md) for the high-level architecture.

## Scope

This security model covers [/components/reporting/](/components/reporting/) and
its subdirectories (excluding tests and test-only targets).

## Security Boundaries & Threat Model

### Process type & sandbox

This code is linked into multiple processes and spans a bidirectional D-Bus
process boundary on ChromeOS:

| Directory | Process | Sandbox | Entry points |
| :--- | :--- | :--- | :--- |
| [/components/reporting/client/](/components/reporting/client/), [/components/reporting/util/](/components/reporting/util/), [/components/reporting/resources/](/components/reporting/resources/) | Browser (Chrome / Ash) | None | Report queue creation, optional policy callbacks, DM token attachment, and rate/resource management |
| [/components/reporting/encryption/](/components/reporting/encryption/), [/components/reporting/compression/](/components/reporting/compression/), [/components/reporting/storage/](/components/reporting/storage/) | Browser (non-ChromeOS Chrome on desktop and Android; on ChromeOS Ash only storage and uploader interfaces are active at runtime) | None | Snappy record compression, X25519/ChaCha20-Poly1305 encryption, Ed25519 key verification, and local disk queue storage |
| [/components/reporting/health/](/components/reporting/health/) | ChromeOS `missived` daemon (external to this repository); no production callers in Chromium | ChromeOS system daemon (`missived`) | Shared health-tracking library compiled for ChromeOS tests and out-of-tree `missived` |
| [/components/reporting/proto/synced/](/components/reporting/proto/synced/) | Browser (Chrome / Ash) and ChromeOS `missived` daemon (external to this repository) | None (Browser) / ChromeOS system daemon (`missived`) | Synced wire-protocol protobufs exchanged bidirectionally over D-Bus via [missive_client.h](/chromeos/dbus/missive/missive_client.h) and [encrypted_reporting_service_provider.h](/chrome/browser/ash/dbus/encrypted_reporting_service_provider.h), and serialized to disk or DMServer |

The threat model for [/components/reporting/](/components/reporting/) assumes
the **most privileged** host, the unsandboxed Browser process.

The component runs in the following configurations:

| Configuration | Security property | Where it is used |
| :--- | :--- | :--- |
| In-process encryption and storage (default on non-ChromeOS) | Per-record X25519 + HKDF-SHA256 + ChaCha20-Poly1305 encryption (`kEncryptedReportingFeature` and `kEncryptedReportingPipeline` enabled by default) and Ed25519-verified server keys in the Browser process | Instantiated at runtime by Chrome on Windows, macOS, Linux, and Android (not instantiated on iOS or Android WebView) |
| Out-of-process ChromeOS `missived` daemon (default on ChromeOS) | Ash Browser enqueues records and receives upload batches over D-Bus using synced protobuf schemas; `missived` performs encryption and disk queue persistence out of process | ChromeOS (Ash Browser) |

### Inputs

- **Untrusted (network-originating):** Server-supplied `SignedEncryptionInfo`
  key rotation payloads received from DMServer and verified against the pinned
  Ed25519 verification key before persistence or use
  ([storage.h](/components/reporting/storage/storage.h),
  [verification.h](/components/reporting/encryption/verification.h)).
- **Untrusted (caller-carried event fields):** Serialized enterprise event
  payloads supplied by Browser callers, which may contain web- or
  user-influenced strings. Most payloads are compressed and encrypted as opaque
  bytes without parsing their inner content, except `*_METRIC` destinations,
  whose payloads are deserialized and validated as `MetricData` protobufs in the
  Browser process
  ([report_queue_impl.h](/components/reporting/client/report_queue_impl.h),
  [metric_data.proto](/components/reporting/proto/synced/metric_data.proto)).
- **Trusted (Browser- and system-owned):** Compiled-in production Ed25519
  verification key, Browser-managed `dm_token` and `EventType` configuration,
  caller `PolicyCheckCallback` decisions, bidirectional D-Bus messages exchanged
  with the ChromeOS `missived` system daemon, and locally persisted queue and
  key files under `DIR_USER_DATA` written by the Browser (treated as local
  profile state under Chromium's global local-attacker model, with persisted
  keys still Ed25519-verified on load via
  [storage.h](/components/reporting/storage/storage.h)).

### Trust relationships

**Defends against a compromised Renderer:** Not applicable: this component runs
in the Browser process (and shares synced library and wire code with the
ChromeOS `missived` daemon), exposes no renderer-reachable Mojo or IPC
interface, and relies on Browser callers to construct report records and enforce
policy checks.

As a shared library, [/components/reporting/](/components/reporting/) relies on
component-level caller obligations at its public API boundary:

- Callers configuring a `ReportQueueConfiguration` are responsible for supplying
  the authoritative `EventType` (device vs. user, which
  [/components/reporting/](/components/reporting/) carries as metadata for
  `ReportQueueProvider` subclasses rather than validating internally), valid
  `dm_token` (empty denotes a device token), and an optional
  `PolicyCheckCallback` enforcing whether reporting is permitted for that
  destination; when omitted, policy checks intentionally succeed
  ([report_queue_configuration.h](/components/reporting/client/report_queue_configuration.h)).
- Callers configuring `StorageOptions` are responsible for supplying the
  production Ed25519 verification key rather than the development key; leaving
  the verification key unset fails closed during signature verification
  ([verification.h](/components/reporting/encryption/verification.h),
  [storage_configuration.h](/components/reporting/storage/storage_configuration.h)).
- External ERP uploaders consuming `EncryptedRecord` batches are responsible for
  stripping the local-only unencrypted `record_copy` field attached for
  `Destination::LOG_UPLOAD` records before transmitting records to DMServer
  ([record.proto](/components/reporting/proto/synced/record.proto)).

### Rule of Two

Cryptographic primitives (X25519, HKDF-SHA256, ChaCha20-Poly1305, and Ed25519)
delegate to BoringSSL
([primitives.h](/components/reporting/encryption/primitives.h)), and record
compression of caller-supplied payloads uses Snappy
([compression_module.h](/components/reporting/compression/compression_module.h)).
Deserialization of server-supplied `SignedEncryptionInfo` (which undergoes
exact key and signature length checks and Ed25519 verification before
persistence or use) and caller-supplied `MetricData` payloads relies on
Chromium's Protobuf parsing exception in
[/docs/security/rule-of-2.md](/docs/security/rule-of-2.md)
([storage.h](/components/reporting/storage/storage.h),
[report_queue_impl.h](/components/reporting/client/report_queue_impl.h)). Local
profile queue files and ChromeOS `missived` D-Bus messages originate from the
Browser or system daemon rather than untrusted web content.

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- Enforces exact key and signature length checks and verifies the Ed25519
  signature over the key ID and public encryption key in server-delivered and
  persisted `SignedEncryptionInfo` payloads against the pinned verification key
  before accepting, persisting, or using a key
  ([verification.h](/components/reporting/encryption/verification.h),
  [storage.h](/components/reporting/storage/storage.h)).
- Encrypts each record with a fresh ephemeral X25519 keypair, HKDF-SHA256
  derived symmetric key, and ChaCha20-Poly1305 AEAD when encryption is enabled,
  except for the local-only unencrypted `record_copy` retained on disk for
  `Destination::LOG_UPLOAD` records and stripped by the uploader before upload
  ([encryption.h](/components/reporting/encryption/encryption.h),
  [primitives.h](/components/reporting/encryption/primitives.h),
  [record.proto](/components/reporting/proto/synced/record.proto)).
- Invokes a queue's configured `PolicyCheckCallback` before enqueueing records
  and attaches that queue's configured `dm_token` to enqueued records
  ([report_queue_configuration.h](/components/reporting/client/report_queue_configuration.h),
  [report_queue_impl.h](/components/reporting/client/report_queue_impl.h)).
- **Historical vulnerability queries:** Historical vulnerabilities in this
  component can be queried in the
  [Chromium issue tracker](https://issues.chromium.org/issues?q=componentid:1456152+type:vulnerability)
  (`componentid:1456152 type:vulnerability`, per `DIR_METADATA`).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Expected feature disablement**:
  - **Out of scope**: Failing queue creation and dropping reports when
    `kEncryptedReportingPipeline` is explicitly disabled; persisting or
    uploading records without encryption or key verification when
    `kEncryptedReportingFeature` is explicitly disabled; or rejecting enqueueing
    when an installed caller `PolicyCheckCallback` denies reporting because the
    governing enterprise policy is unset or disabled.
  - **In scope**: Disabling `kEncryptedReportingPipeline` or
    `kEncryptedReportingFeature` without user or administrator action;
    persisting or uploading plaintext records while `kEncryptedReportingFeature`
    is enabled (outside `Destination::LOG_UPLOAD`'s local-only `record_copy`),
    persisting `record_copy` for non-`LOG_UPLOAD` destinations, or transmitting
    `record_copy` over the network; bypassing Ed25519 key signature verification
    when encryption is enabled; enqueueing records despite an installed
    rejecting `PolicyCheckCallback` (subject to Chromium's enterprise-policy
    threat model in [/docs/security/faq.md](/docs/security/faq.md)); cross-queue
    `dm_token` misattribution inside
    [/components/reporting/](/components/reporting/); or memory corruption
    during record serialization, compression, encryption, or queue storage.

## Design Justifications & Accepted Risks

These entries give design rationale with citations. A risk called accepted here
was accepted by the component owners; none records a separate security review.

### Fixed zero nonce in per-record ChaCha20-Poly1305 encryption

Each report record is encrypted independently with a freshly generated ephemeral
X25519 keypair and a single-use symmetric key derived via saltless, infoless
HKDF-SHA256. Because each derived symmetric key is used once for a single
record, the encryptor pairs it with a fixed all-zero ChaCha20-Poly1305 nonce
prepended to the ciphertext for Tink compatibility
([encryption.h](/components/reporting/encryption/encryption.h),
[primitives.h](/components/reporting/encryption/primitives.h)). Any caller or
code path that reuses an ephemeral keypair or derived symmetric key across
multiple records breaks AEAD confidentiality and authenticity and remains in
scope.

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).

## Further Documentation

- [ReportQueueProvider entry point](/components/reporting/client/report_queue_provider.h):
  Client lifecycle and `kEncryptedReportingPipeline` feature gating for ERP
  report queues.
- [Encryption module interface](/components/reporting/encryption/encryption_module_interface.h):
  Interface and `kEncryptedReportingFeature` flag controlling record encryption.
