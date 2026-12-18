# NVTX Event Service — Runtime and Policy Specification

Version: 2.7
Status: Implementation contract for the C17 service layer

## 1. Purpose and format boundary

NVTX remains Nebulon's native `.nvtx` binary log format. This service adds the operating-system event-log model around the existing NVTX storage engine: registered providers, stable event IDs, named channels, authorization, bounded ingestion, event subscriptions, retention hooks, query, and resumable forwarding.

This is not an EVTX clone. It does not use Microsoft's on-disk structures, magic values, chunk rules, or binary compatibility claims. Windows Event schema XML is an export representation only.

## Typed message insertion values

Event manifests may provide a bounded message template. Producers can call `nvtx_service_emit_values` with up to 16 typed insertion values. Supported types are UTF-8 string, unsigned decimal, signed decimal, hexadecimal and boolean. Templates use `%1` through `%16`; `%%` emits an escaped percent. The renderer does not interpret printf conversion strings, widths, precision, or pointer conversions. Missing/invalid insertion values, unknown token syntax, and output exceeding the native 500-byte message limit are rejected before the event is submitted. The normal authorization, identity resolution, rate limiting, redaction and queue policy still apply because the formatted event is passed through the ordinary emit path.

## 2. Provider and event catalog

A provider is identified by a stable RFC-4122 textual GUID and a human-readable name. Each event definition binds:

- Provider GUID and provider-local numeric Event ID, with a provider event schema version.
- Stable eight-character Nebulon event code.
- Channel, component, source and task.
- Windows-compatible level (0 LogAlways, 1 Critical, 2 Error, 3 Warning, 4 Information, 5 Verbose).
- Task, opcode, 64-bit keyword mask, error code and message template.
- Audit, sensitive, no-forward, critical and rate-limit policy flags.

The provider-local pair (provider GUID, Event ID) and the NVTX event code are unique in a service instance. Legacy `BOOTxxxx` NBM events retain their low numeric IDs; the detailed `NBM_xxxx` subsystem family uses the reserved `0x8000 | suffix` range where suffix collisions exist. The built-in catalog is generated from `event-codes.csv`; callers register channels first, then call `nvtx_service_register_builtin_catalog` with the authorized configuration principal.

Provider GUIDs in the current built-in catalog are Nebulon-assigned identifiers. They are not Windows publisher registrations and do not install Windows message resources.

## Persistent provider and event catalog

The service also supports an optional durable provider/event catalog snapshot through `catalog_load` and `catalog_save`. The versioned catalog contains only pointer-free provider and event metadata; runtime rate-window counters are reset on recovery. The backend must authenticate/validate loads and atomically persist saves before returning success. Catalog callbacks execute under the service lock and must not re-enter the service. Configure both callbacks together; `require_durable_catalog=1` makes their presence mandatory. If no durable catalog is configured, the kernel must re-register signed provider and event manifests on every service start. Channel logger handles are deliberately runtime-only. Channel names, archive destinations, retention limits, severity masks and policy flags are included in catalog snapshot version 2 and restored as pending policies; the OS attaches each policy to its newly opened authenticated NVTX logger by registering that channel during boot. Channel policy changes are saved transactionally before the update API reports success. If persistence fails, the in-memory policy change is rolled back.

## 3. Channels

A channel owns a caller-opened NVTX logger and optional archive policy. The service borrows the logger pointer; the caller must keep it alive until the service is destroyed and must not mutate it outside the service's synchronization domain. Before destroy, the OS must call the authorized shutdown operation to reject new producers and drain queued events, then quiesce workers and detach or quiesce all callback sinks. A zero event budget means drain all; if a finite shutdown budget leaves queued records, shutdown returns `NVTX_SERVICE_PENDING` and the caller must continue shutdown until the queue is empty.

The `Boot` channel is synchronous-durability by default. The `Security` channel is automatically marked audit, protected and synchronous-durability, cannot be disabled through the service, and cannot be cleared through the service. Other channels may opt into synchronous durability with `NVTX_CHANNEL_SYNC_ALL`. Clearing any other channel requires an archive destination. The service temporarily freezes new submissions to that channel, drains all previously accepted queue items, then archives the previous authenticated log before opening a fresh one; the service never clears by truncating the active history. A concurrent clear or channel-policy update returns `NVTX_SERVICE_BUSY` while this boundary is in progress. Other channel policy is selected by the channel configuration. Channels must use authenticated NVTX v5 loggers; registration fails closed for an unauthenticated logger. The `NVTX_CHANNEL_ENABLED` flag is honored exactly at registration; a channel without it starts disabled. The built-in `Security` channel is always enabled, audit and protected.

The service supports authorized runtime updates to channel severity masks, archive path, retention limits and policy flags. Protected/audit invariants cannot be weakened through the update API. When a durable catalog backend is configured, channel policy is persisted with the provider/event catalog. The OS still owns logger creation and channel-to-logger attachment. Without a durable catalog backend, the OS must persist and restore channel settings through NCONFIG/NCFG before service startup. Channel configuration, including archive destination and retention count, must be validated before registration.

## 4. Authorization and synchronization

The authorization callback is mandatory in practice: if it is absent or does not explicitly return allow, the operation is denied. It receives the caller-supplied principal, action and channel. Principals are opaque OS-defined identities; the service does not invent a root identity or trust a PID as an identity.

Lock and unlock callbacks, an authorization callback, and an identity-resolution callback are mandatory. Identity resolution must derive PID and CPU from the trusted OS principal; producer-supplied PID/CPU values are not accepted. Lock and unlock callbacks must provide mutual exclusion with correct acquire/release semantics. All access to a shared NVTX logger through this service is serialized. The clock callback supplies monotonic seconds for token-window rate limiting; configurations that enable a default rate limit must provide it. Per-event rate limits are rejected if no clock exists.

## 5. Ingestion and durability

Producers submit registered event codes and bounded messages. The service applies channel enablement, severity filtering, authorization, redaction, rate limiting and bounded-queue policy before accepting an event.

The queue reserves capacity for critical and audit events. Critical/audit events are inserted ahead of ordinary queued events while preserving FIFO order within each priority class. Critical/audit items are placed ahead of ordinary items; when full, they may evict an ordinary queued event. Ordinary events cannot consume the reserved portion. Critical/audit submissions and every event in a synchronous-durability channel drive the drain worker until that specific item is persisted. If another drain worker is already active, the item remains accepted in the queue and `emit` returns `NVTX_SERVICE_PENDING`; callers must not resubmit it. A storage write failure returns `NVTX_SERVICE_STORAGE_ERROR` while retaining the queued head for a later retry. If the event itself was committed but archive rotation then failed, `emit` returns `NVTX_SERVICE_PERSISTED_WARNING`; the caller must not resubmit it. Once shutdown begins, new producers and registration/configuration operations return `NVTX_SERVICE_SHUTTING_DOWN`; shutdown can be retried after `NVTX_SERVICE_BUSY` or `NVTX_SERVICE_PENDING` until the queue is empty. Queue drops and policy failures are counted and audited where the Security/System channels are available.

The service supports an optional durable queue snapshot backend through `queue_load` and `queue_save` in `nvtx_service_config`. The callbacks exchange a versioned, bounded, pointer-free snapshot of the pending queue. The backend's `save` callback MUST replace the snapshot atomically and make it durable before returning success; `load` MUST authenticate/validate the stored bytes and reject tampered or truncated data. Callbacks execute while the service lock is held and MUST NOT re-enter NVTX service APIs. Configure both callbacks together. Set `require_durable_queue=1` to refuse service creation unless the backend is configured; without it, the service remains explicitly volatile.

On service creation, a valid pending snapshot is restored. The OS must re-register the provider/event catalog and attach the channel loggers before asking the worker to drain recovered records. Queue acceptance is acknowledged only after the new snapshot has been durably saved. After the NVTX record commits, the service saves a snapshot with the head removed. If power fails between the NVTX commit and that snapshot replacement, the old queue item can replay and create a duplicate. Therefore this backend provides **at-least-once replay**, not exactly-once delivery. The durable backend is responsible for authenticated storage and atomic replacement; a future event-ID/deduplication transaction shared with the NVTX writer is required for exactly-once semantics.

## 6. Query, subscription and retention

Queries use the native NVTX cursor and support time range, severity, event-code prefix, component, process ID, CPU ID, error code, failure-only and exclusive sequence-window filters. Administrative flush and global statistics are separately authorized actions. The service query extension additionally filters by provider GUID, provider-local EventID, Windows level range and required/excluded keyword masks. Invalid severity names, malformed event prefixes, reversed time/sequence windows, out-of-range levels and overlapping required/excluded keyword masks are rejected instead of being interpreted as broader queries. Authorized callers can enumerate provider, channel and event catalogs, including channel retention/security settings and complete event metadata. Channel authorization is checked before data is returned. Sensitive messages are redacted again on query using the event classification and caller redaction policy. Authenticated cursor reads re-check the HMAC chain for each chunk; I/O and authentication failures are propagated, and partial query results are discarded rather than reported as a successful result. The service returns `NVTX_SERVICE_INTEGRITY_ERROR` for authenticated-log validation failures. Local export has a separate authorization action and resumable sequence cursor; sensitive events are excluded.

Subscribers receive events only after successful persistence. Subscriber, export and forward callbacks receive provider GUID, EventID, event version, level, task, opcode and keywords. Callbacks run outside the service lock, should be nonblocking, and must not retain the record pointer after the callback returns. Subscription IDs are service-instance scoped. Unsubscribe removes the subscription from future drain snapshots, but a callback already copied by an in-flight drain may still execute. The subscriber context must remain alive until the service worker is externally quiesced; unsubscribe is not a callback-join primitive.

Retention delegates to NVTX's backup rotation implementation. Archive directories and limits are configured by the caller. A nonzero archive-retention limit requires directory enumeration and delete callbacks; limits of 256 or more are rejected because the implementation uses a bounded 256-entry directory snapshot. A zero limit means unlimited archive retention. Retention is never silently skipped when the platform cannot enforce it. A rotation failure is surfaced and audited; the just-written event remains persisted.

## Bookmarks and resumable queries

A bookmark contains a format version, channel name, immutable NVTX log UUID and exclusive sequence position. `nvtx_service_bookmark_create` rejects a sequence newer than the channel's current committed sequence. `nvtx_service_query_bookmark` verifies the channel and log UUID still match, rejects malformed or stale bookmarks, then resumes with the bookmark sequence as the exclusive lower bound. The operation calls the normal authorized query path; a bookmark is a cursor, never an access token. A bookmark is invalidated when the active log is replaced/rotated to a new log UUID. The OS may persist the fixed-size bookmark structure in NCONFIG or another caller-owned durable store.

## Subscriber delivery worker

Persistence and subscriber execution are separate. The drain worker snapshots the currently registered subscribers and enqueues bounded delivery records into a fixed 64-entry queue after the NVTX record commits. It never invokes subscriber code inline. A dedicated OS worker calls `nvtx_service_dispatch_subscribers`; callbacks execute outside the service lock. A full delivery queue drops that subscriber notification (not the persisted event) and increments `subscriber_dropped`. This is best-effort local notification, not durable delivery. Unsubscribe prevents future snapshots but does not cancel an already queued callback. The owner of a subscriber context must keep it alive until the dispatch worker is quiesced and all queued callbacks have completed. Shutdown orchestration must stop producers, drain event ingestion, dispatch or explicitly abandon pending notifications according to OS policy, then quiesce the subscriber worker before destroying the service.

## 7. Forwarding contract

Forwarding and export are callback boundaries, not a built-in network stack. Both re-evaluate the redaction policy for each record and pass a redacted copy when policy requires it. Export has a separate authorization action and counter; sensitive records are excluded from both remote forwarding and export. The service enforces channel authorization, no-remote policy, no-forward and sensitive-event exclusions, and a resumable sequence cursor. The transport callback must implement mutually authenticated transport, peer identity validation, encryption in transit, replay protection, durable receiver acknowledgement and retry policy. The returned last-acknowledged sequence is the resume point.

The service does not claim remote delivery merely because a callback was invoked. A nonzero callback result is reported as `NVTX_SERVICE_FORWARD_ERROR`. Authenticated-log validation errors are surfaced as `NVTX_SERVICE_INTEGRITY_ERROR` and block forwarding/export; the relevant failure counters and Security audit event are updated when available.

## 8. Privacy

Events marked sensitive are redacted before entering the in-memory queue. The optional redaction policy can additionally redact or reject messages. A redaction-policy error fails closed, increments the relevant denial/failure counter and emits a Security audit event when the built-in Security catalog/channel is available. Sensitive events are never forwarded or exported. The dynamic redaction callback is also applied to query, forwarding and export; unclassified records returned by a service query have their message redacted by default. Callers must classify fields before constructing a message; credentials, private keys, tokens and raw secrets must never be supplied to the logging API.

## 9. Operational counters

The service exposes accepted, persisted, denied, rate-limited, queue-dropped, storage-failure, forwarded, forwarding-failure, exported and export-failure counters, plus current queue/provider/channel/event counts. These are runtime counters and reset with the service instance; they are not a durable performance history.

## 10. Explicit non-claims and remaining engineering

The current implementation is a service foundation, not a complete Windows Event Log replacement. The following are still required before production parity can be claimed:

1. Persistent event-service queue/WAL for ordinary events, crash replay and exactly-once or explicitly at-least-once recovery semantics. Critical/audit writes already attempt synchronous persistence, but the whole service is not yet crash-restart durable.
2. Durable channel configuration and ACL persistence in NCONFIG, including identity lifecycle and audited policy changes.
3. Persistent emergency/WAL path and a documented full-disk policy; the current critical/audit path synchronously drains to NVTX but has no independent reserved emergency disk.
4. Provider message-resource compiler, localized templates, insertion-string typing, parameter validation and event schema versioning.
5. A stable, documented remote wire protocol with authenticated encryption, receiver acknowledgements, replay protection, certificate/key rotation and offline buffering.
6. Signed export bundles and authenticated archive manifests; XML output alone is not signed evidence.
7. A real-time service scheduler, process isolation, service restart/recovery and a kernel/boot API integration.
8. TPM-backed integrity-key provisioning, rotation, revocation, recovery and anti-rollback anchoring. The logger accepts a protected key from the platform but does not itself implement the complete TPM lifecycle.
9. Parser fuzzing, fault injection, disk-full, power-loss, concurrent-producer and retention stress campaigns, plus physical UEFI/FAT/TPM validation and independent review.
10. Persist custom provider metadata with the native log so custom GUID/EventID/task/opcode/keyword definitions survive catalog changes; built-in metadata is currently used by the XML exporter. Validate the XML import workflow with actual Windows Event Viewer tooling and publisher resources.

Do not describe the current queue as durable, the callback as secure transport, XML as EVTX, or this service layer as complete Windows parity.
