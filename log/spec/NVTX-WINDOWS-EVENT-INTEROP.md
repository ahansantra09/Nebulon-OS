# NVTX Windows Event interoperability

## Purpose

NVTX is Nebulon's native event logging subsystem. The .nvtx file is a Nebulon-defined binary format with its own chunking, recovery, CRC and HMAC rules. It is not a Microsoft .evtx file and must never be renamed to .evtx.

The nvtxdump XML output uses the Windows Event schema namespace and the standard event envelope: Events document root, Event element in http://schemas.microsoft.com/win/2004/08/events/event, System metadata, and EventData named fields.

This is an interchange/export representation. It is suitable for XML-aware processing and mapping into Windows event tooling, but it does not by itself register a Windows event provider, supply message resources, or create a native Windows event log.

## Field mapping

| Windows Event field | NVTX source |
|---|---|
| Provider Name | Nebulon- plus the resolved NVTX component |
| EventID | Numeric suffix of the 8-character NVTX event code (decimal when digits-only; hexadecimal when A-F is present) |
| Version | 0 |
| Level | INFO=4, WARN=3, CRITICAL=1 |
| Task / Opcode | 0; original task name is retained in EventData |
| Keywords | 0x0 (not yet assigned) |
| TimeCreated SystemTime | UTC event timestamp |
| EventRecordID | NVTX per-log record sequence |
| Correlation ActivityID | Boot-session UUID |
| Execution ProcessID | NVTX process ID |
| Execution ProcessID | NVTX process ID; CPU remains a named EventData field |
| Channel | Nebulon/Boot |
| Computer | Stable Nebulon device identifier derived from the machine UUID |
| EventData | EventCode, OSCode, Severity, Component, Source, Task, Failure, ErrorCode, Message, BootSessionID, CPU and Sequence |

XML text values are escaped before output. Event codes remain in EventData so provider-local numeric EventIDs do not lose their original Nebulon identity.

## Security and validation

The dumper verifies the NVTX file before exporting records. Authenticated v5 logs require the corresponding 32-byte integrity key; a missing or incorrect key does not silently downgrade the export to an unauthenticated read. CRC32 remains an accidental-corruption check and HMAC-SHA-256 provides keyed authenticity for the authenticated format.

An XML export is not itself cryptographically signed. Preserve the original .nvtx file and its authentication key lifecycle as the evidence source. Treat exported XML as a derivative report.

## Work required for full Windows Event Log-class functionality

1. Native EVTX compatibility: a separately specified, independently tested .evtx reader/writer or supported conversion tool. NVTX must retain its own extension and format identity.
2. Provider manifests: stable provider GUIDs, provider metadata, channel definitions, event templates, numeric IDs, levels, tasks, opcodes, keywords and localized message resources.
3. Channel service: named channels, retention policy, per-channel configuration and isolation.
4. Access control: authorization for event producers, readers, clear/reset, archive and export operations.
5. Service model: a protected runtime logging service with bounded queues, backpressure, crash isolation and producer identity.
6. Auditing: explicit audit policy, privileged-operation records, log-clear records, export records and protected retention.
7. Forwarding: authenticated remote forwarding, replay protection, acknowledgements and retry/backpressure policy.
8. Key lifecycle: TPM-backed key provisioning, rotation, revocation, recovery and anti-rollback anchoring. Physical TPM validation remains separate from vTPM CI.
9. Privacy: field classification, redaction rules and a policy preventing credentials or secret material from entering event messages.
10. Assurance: fuzzing, fault injection, power-loss testing, disk-full testing, archive-retention testing and independent security review.

## Compatibility statement

The current XML output is Windows Event schema-shaped XML. It is not a native .evtx container, does not guarantee Event Viewer can open it as a saved event-log file, and does not provide Windows Event Log service semantics. Those require the separate deliverables above.
