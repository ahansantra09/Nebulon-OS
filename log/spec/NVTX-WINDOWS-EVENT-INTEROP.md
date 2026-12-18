# NVTX Windows Event interoperability

## Purpose

NVTX is Nebulon's native event logging subsystem. The .nvtx file is a Nebulon-defined binary format with its own chunking, recovery, CRC and HMAC rules. It is not a Microsoft .evtx file and must never be renamed to .evtx.

The nvtxdump XML output uses the Windows Event schema namespace and the standard event envelope: Events document root, Event element in http://schemas.microsoft.com/win/2004/08/events/event, System metadata, and EventData named fields.

This is an interchange/export representation. It is suitable for XML-aware processing and mapping into Windows event tooling, but it does not by itself register a Windows event provider, supply message resources, or create a native Windows event log.

## Field mapping

| Windows Event field | NVTX source |
|---|---|
| Provider Name | Registered built-in provider display name; unknown codes fall back to Nebulon- plus component |
| Provider GUID | Stable Nebulon provider GUID from the built-in event catalog; omitted for unknown codes |
| EventID | Provider-local numeric Event ID from the built-in catalog; unknown codes fall back to the suffix of the 8-character NVTX event code |
| Version | Provider event schema version from the built-in manifest; 0 for unknown codes |
| Level | Registered Windows-compatible provider level; built-ins map INFO=4, WARN=3, CRITICAL=1 |
| Task / Opcode | Registered numeric task/opcode metadata; current built-ins use zero; original task name is retained in EventData |
| Keywords | Registered 64-bit provider keyword mask |
| TimeCreated SystemTime | UTC event timestamp |
| EventRecordID | NVTX per-log record sequence |
| Correlation ActivityID | Boot-session UUID |
| Execution ProcessID | Trusted process ID resolved by the OS event service; CPU remains a named EventData field |
| Channel | Registered event channel (Boot, Security, or System); unknown codes fall back to Nebulon/Boot |
| Computer | Stable Nebulon device identifier derived from the machine UUID |
| EventData | EventCode, ProviderGuid, ProviderName, EventId, OSCode, Severity, Component, Source, TaskName, MessageTemplate, Failure, ErrorCode, Message, BootSessionID, CPU and Sequence |

XML text values are escaped, validated as UTF-8, and invalid XML 1.0 code points are replaced before output. Event codes remain in EventData so provider-local numeric EventIDs do not lose their original Nebulon identity.

## Security and validation

The dumper verifies the NVTX file before exporting records. Authenticated v5 logs require the corresponding 32-byte integrity key; a missing or incorrect key does not silently downgrade the export to an unauthenticated read. CRC32 remains an accidental-corruption check and HMAC-SHA-256 provides keyed authenticity for the authenticated format.

An XML export is not itself cryptographically signed. Preserve the original .nvtx file and its authentication key lifecycle as the evidence source. Treat exported XML as a derivative report.

## Work required for full Windows Event Log-class functionality

1. Native EVTX binary compatibility is deliberately not a goal for NVTX. If a Windows-native .evtx file is ever required, implement it as a separate converter/exporter; never change NVTX storage or rename .nvtx files.
2. Provider metadata is now registered for the built-in catalog (stable GUIDs, numeric IDs, levels, tasks, opcodes, keywords and channels). Remaining: third-party provider manifest loading, schema versioning, event templates with typed insertion strings, and localized message resources.
3. Channel service: named channels, per-channel severity policy, authenticated logger registration, retention/rotation, protected Security channel, enable/disable and query/clear/export authorization are implemented in the service layer. Durable NCONFIG-backed channel policy and stronger isolation remain outstanding.
4. Access control: callback-based principal authorization is implemented for producer, reader, clear, configure, subscribe, export and forward operations; production kernel ACL policy and privilege separation remain outstanding.
5. Service model: bounded queueing, critical/audit reserve, trusted process identity resolution, rate limiting, redaction and subscriptions are implemented. Durable queue/WAL, worker isolation and restart recovery remain outstanding.
6. Auditing: built-in audit event definitions, protected Security channel policy and administrative/denial/queue/rate-limit/archive/redaction audit hooks are implemented. Full tamper-evident administrative audit coverage and protected retention policy remain outstanding.
7. Forwarding: authorized resumable callback interface and sensitive/no-forward exclusions are implemented. Authenticated remote transport, replay protection, durable acknowledgements and retry/backpressure remain the transport owner's responsibility.
8. Key lifecycle: TPM-backed key provisioning, rotation, revocation, recovery and anti-rollback anchoring. Physical TPM validation remains separate from vTPM CI.
9. Privacy: typed field classification and a kernel-enforced policy preventing credentials or secret material from entering event messages; current sensitive flags and redaction callbacks are enforcement hooks, not a complete classifier.
10. Assurance: fuzzing, fault injection, power-loss testing, disk-full testing, concurrency testing, archive-retention testing and independent security review remain outstanding.

## Compatibility statement

The current XML output is Windows Event schema-shaped XML. It is not a native .evtx container, does not guarantee Event Viewer can open it as a saved event-log file, and does not provide Windows Event Log service semantics. Those require the separate deliverables above.
