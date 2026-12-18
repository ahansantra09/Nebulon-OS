# NVTX / Windows Event Log Feature Parity

Version: 1.0
Status: implementation inventory and engineering acceptance criteria

## Format boundary

NVTX remains Nebulon's native .nvtx format. It is not a Microsoft .evtx
reader/writer and must not adopt Microsoft's undocumented container layout.
Windows interoperability is provided through documented XML or other
explicitly versioned interchange formats.

"Windows Event Log grade" means matching the relevant service capabilities
and security/reliability properties, not copying the EVTX bytes. It does not
mean implementing Windows ETW, which is a separate tracing/session subsystem.

## Feature inventory

| Windows capability | NVTX implementation | Remaining work / acceptance condition |
|---|---|---|
| Publisher/provider identity | Runtime provider GUID/name manifests; optional authenticated persistent catalog snapshot and recovery | Provider removal/update lifecycle, signed schema generations and durable channel policy remain |
| Event IDs and versions | Provider-local event IDs, event versions, task, opcode, keywords in optional persistent catalog | Bind immutable catalog generations to each log/archive; retain metadata after provider removal and implement signed schema generation history |
| Message resources | Bounded typed %1..%16 insertion API; string, signed/unsigned integer, hex, boolean | Locale-specific resource packs, pluralization, fallback locale and stable resource IDs |
| Channels | Named channels, enabled/protected/audit/no-remote/synchronous flags | Channel names, archive destination, retention limits, severity masks and flags persist transactionally in catalog snapshot v2; logger handles remain runtime-bound and are reattached during boot | Analytic/debug/operational/admin channel classes, channel ACLs and inheritance |
| Channel access | Mandatory kernel authorization callback; deny by default | Persistent ACL/role model, inheritance, audited policy updates and security descriptor semantics |
| Event levels | Windows-compatible 0..5 metadata in event manifests | Preserve exact level in the durable record/catalog after reboot; current native record severity remains the three NVTX categories |
| Tasks, opcodes, keywords | Manifest metadata and query filters | Durable catalog association, standard keyword taxonomy and message rendering |
| Event filtering | Time/sequence/severity/component/event/failure and service provider/ID/level/keyword/PID/error/CPU filters | Query language/parser, stable pagination, bookmark tokens and correct post-filter result limits |
| Bookmarks | Versioned bookmark bound to channel name, immutable log UUID and sequence; every resume query re-authorizes the caller | Optional caller-side durable bookmark storage and authenticated bookmark sealing if bookmarks are ever accepted across trust boundaries |
| Subscriptions | Authorized subscribers with a separate 64-entry bounded delivery queue, explicit dispatch worker and overflow counter; subscriber callbacks no longer run inline in the persistence drain | Durable notification replay/seek, per-subscriber acknowledgement, subscription filters and guaranteed delivery |
| Reliable ingestion | Bounded priority queue; optional versioned durable snapshot callbacks; replay of queued records after service restart; durable acceptance requires atomic backend save | Exactly-once deduplication across NVTX commit and queue-ack transaction, append-only WAL/spool compaction, persistent full-disk policy and power-loss validation |
| Crash recovery | NVTX dirty-state recovery, committed records, CRC and chained HMAC | Power-cut testing on real storage, recovery journal for service queue and archive/catalog transactions |
| Retention and archival | Rotation and bounded archive retention hooks | Age/size/count enforcement across reboot, archive manifests, transactional archive/clear and restore workflow |
| Clear operation | Freeze, drain and archive; never truncate active history | Atomic archive handoff, restore validation and persistent operator audit |
| Forwarding | Authorized callback with resume sequence and redaction | Built-in authenticated transport, mutual identity, encryption, receiver ACKs, retry/backoff, deduplication and remote policy |
| Export | Windows Event schema XML exporter and callback export API | Signed export manifests, typed field fidelity, locale rendering, chain-of-custody and tamper-evident bundles |
| Integrity | HMAC-SHA-256 header/chunk chain and CRC for accidental corruption | TPM-backed key lifecycle, anti-rollback anchor, key rotation/recovery and external verifier |
| Privacy | Sensitive flags, redaction callback, no-forward policy | Typed field classification, per-field redaction and data retention/privacy policy |
| Diagnostics | Service counters, channel stats, parser/export tools | Operational health channel, queue latency/drop metrics, storage pressure alarms and support bundle |
| Administration | C17 service APIs for register/list/configure/flush/clear/shutdown | nvtxctl administration utility, policy inspection, backup/restore and repair workflows |
| Windows interchange | Windows Event XML envelope | Validate output with Windows tooling and document unsupported semantics; XML is not native EVTX |

## Implemented typed message insertion

The service now supports nvtx_service_emit_values and log-bound query bookmarks. A provider can define a
message template with %1 through %16, and a producer supplies typed values.
The formatter accepts strings, signed and unsigned decimal integers,
hexadecimal integers and booleans. %% produces a literal percent sign.
Arbitrary printf format strings are never executed. Rendering is bounded by
the NVTX message-size limit and then follows the ordinary event authorization,
identity, rate-limit, redaction and ingestion path.

## Release gates before claiming Windows-class parity

1. Upgrade the durable queue snapshot backend to an append-only authenticated
   WAL with crash-safe compaction; coordinate event IDs with NVTX commits to
   eliminate replay duplicates. The current snapshot backend is at-least-once.
2. Persistent provider/event/channel catalog with schema generations and
   transactional NCONFIG updates.
3. Correct query pagination over filtered results; bookmark identity binding is implemented, while durable bookmark storage remains the caller's responsibility.
4. A real subscription worker with bounded per-subscriber queues and explicit
   delivery semantics.
5. Built-in mutually authenticated forwarding with encryption, receiver
   acknowledgements, retry/backoff and deduplication.
6. Signed export bundles and archive manifests, plus an independent verifier.
7. TPM-backed key provisioning/rotation and anti-rollback integration.
8. Fuzzing, disk-full, torn-write, power-loss, concurrency and physical UEFI
   storage/TPM validation.

## Non-goals

- Native Microsoft .evtx binary compatibility.
- Implementing Windows ETW session control or kernel trace providers as part of
  the event-log storage format.
- Claiming security guarantees that depend on kernel ACL, TPM, storage, or
  transport callbacks before those OS subsystems exist and are integrated.
