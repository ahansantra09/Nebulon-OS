# NVTX Security Requirements and Current Status

## Security objective

Provide a Windows Event Log-inspired audit trail for Nebulon: structured events, stable event identifiers, crash recovery, bounded retention, tamper evidence, protected access, and export/forwarding capability.

NVTX is not currently Windows-equivalent. The items below distinguish implemented reliability from security features that remain outstanding.

## Implemented

- NVTX v5 authenticated file headers using HMAC-SHA-256.
- Per-chunk HMAC-SHA-256 with a previous-chunk MAC link; protected mode fails closed on missing/wrong keys and chain/MAC failures.
- Device-key injection API (`nvtx_set_integrity_key`) with a 16-byte SHA-256 key identifier; key bytes are zeroized when the logger is destroyed.

- Header, record, footer and chunk structural validation.
- CRC32 for accidental corruption detection.
- Per-record CRC and commit marker.
- Per-chunk records CRC and header CRC.
- Chunk validation before records are exposed.
- Recovery by scanning fixed-size committed chunk extents, including a chunk committed before its file-header index update.
- Dirty marker persisted before modifying a previously clean log.
- Footer written and synchronized before the clean header is committed.
- Stable boot-session UUID across records and log rotation.
- Unique event-code registry validation in CI.
- Windows Event schema XML export with a standard Events/Event/System/EventData envelope; this is an interchange representation, not native EVTX or a security boundary.
- Backup rotation and bounded archive retention in the Nebuloader UEFI wrapper.
- Reset writes an audit marker into the new log.
- Strict C17 build and fault-injection regression tests.

## Not implemented — security blockers

1. **Cryptographic authenticity:** NVTX v5 now authenticates headers and chunk contents with HMAC-SHA-256 and chains chunks. TPM key provisioning, anti-rollback anchoring, and end-to-end UEFI key loading still need to be integrated and tested.
2. **Protected key lifecycle:** NVTX has no dedicated TPM-backed integrity-key provisioning, rotation, revocation or recovery flow.
3. **Offline tamper resistance:** the EFI System Partition is not protected from offline modification merely because it contains an NVTX file.
4. **Access control:** the logger does not implement channel ACLs, per-process authorization or a protected runtime log service.
5. **Remote forwarding:** no authenticated remote event forwarding or centralized audit collector is implemented.
6. **Privacy policy:** no systematic redaction/classification policy prevents secrets or personal data from entering messages.
7. **Transactional compaction:** compaction is fail-closed and returns `NVTX_STATUS_FULL` when shrinking would be required. It does not destructively rewrite records.
8. **Independent assurance:** no external security review, fuzzing campaign or physical-TPM validation has been completed for NVTX.

## Required path to Windows-class audit protection

- Complete the TPM-backed integrity-key provider, anti-rollback anchoring, and end-to-end UEFI key loading.
- Reject missing keys, wrong device identity, invalid MACs and chain discontinuities in protected mode.
- Define recovery behavior for key rotation and TPM replacement without silently accepting unauthenticated history.
- Add channel permissions, event-source authorization, log redaction, signed export and authenticated remote forwarding.
- Fuzz the binary parser and test torn writes, disk-full, power loss, malicious metadata and archive-retention edge cases.
- Validate on physical TPM hardware and real UEFI/FAT implementations.

## Important distinction

The current CI tests prove structural integrity, authenticated-log checks and the tested accidental-corruption handling scenarios. The XML exporter is covered by a strict-build smoke test for its event envelope and escaping; it does not prove Windows Event Viewer compatibility or native EVTX interoperability. They do **not** prove that logs are tamper-proof against an attacker who can modify the EFI partition, nor that the overall operating system has Windows-level security.

## Event-service security boundary

The C17 event-service layer adds mandatory principal authorization, kernel-resolved process/CPU identity, mandatory lock callbacks, authenticated-logger-only channel registration, a protected Security channel, sensitive-message redaction, per-event rate limits, reserved queue capacity for critical/audit events, and authorization for query, clear, configure, subscribe, export and forwarding. Critical/audit events request synchronous drain before successful emit completion.

These are enforcement hooks, not a complete security policy by themselves. The kernel must implement the authorization and identity callbacks correctly, keep logger handles private to the service, persist channel policy securely, and treat audit-channel/storage failures as security-health failures. The queue remains volatile for ordinary events until drained; it is not a durable write-ahead log. Export and forwarding callbacks must implement their own output/transport security. Sensitive records are excluded from export and forwarding.

The built-in XML exporter resolves provider GUID, provider name, channel, EventID, level, task, opcode and keyword metadata from the built-in catalog. XML remains unsigned derivative output and is not the integrity boundary; preserve and authenticate the original NVTX file.
