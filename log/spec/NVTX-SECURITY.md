# NVTX Security Requirements and Current Status

## Security objective

Provide a Windows Event Log-inspired audit trail for Nebulon: structured events, stable event identifiers, crash recovery, bounded retention, tamper evidence, protected access, and export/forwarding capability.

NVTX is not currently Windows-equivalent. The items below distinguish implemented reliability from security features that remain outstanding.

## Implemented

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
- Backup rotation and bounded archive retention in the Nebuloader UEFI wrapper.
- Reset writes an audit marker into the new log.
- Strict C17 build and fault-injection regression tests.

## Not implemented — security blockers

1. **Cryptographic authenticity:** CRC32 is not a MAC or signature. An offline editor can alter records and recompute CRCs. There is no TPM-backed HMAC chain or signed checkpoint yet.
2. **Protected key lifecycle:** NVTX has no dedicated TPM-backed integrity-key provisioning, rotation, revocation or recovery flow.
3. **Offline tamper resistance:** the EFI System Partition is not protected from offline modification merely because it contains an NVTX file.
4. **Access control:** the logger does not implement channel ACLs, per-process authorization or a protected runtime log service.
5. **Remote forwarding:** no authenticated remote event forwarding or centralized audit collector is implemented.
6. **Privacy policy:** no systematic redaction/classification policy prevents secrets or personal data from entering messages.
7. **Transactional compaction:** compaction is fail-closed and returns `NVTX_STATUS_FULL` when shrinking would be required. It does not destructively rewrite records.
8. **Independent assurance:** no external security review, fuzzing campaign or physical-TPM validation has been completed for NVTX.

## Required path to Windows-class audit protection

- Add a TPM-backed integrity-key provider and HMAC-SHA-256 authentication for each chunk.
- Chain each authenticated chunk to the previous chunk and authenticate the file header/checkpoints.
- Reject missing keys, wrong device identity, invalid MACs and chain discontinuities in protected mode.
- Define recovery behavior for key rotation and TPM replacement without silently accepting unauthenticated history.
- Add channel permissions, event-source authorization, log redaction, signed export and authenticated remote forwarding.
- Fuzz the binary parser and test torn writes, disk-full, power loss, malicious metadata and archive-retention edge cases.
- Validate on physical TPM hardware and real UEFI/FAT implementations.

## Important distinction

The current CI tests prove structural integrity and accidental-corruption handling under the tested scenarios. They do **not** prove that logs are tamper-proof against an attacker who can modify the EFI partition, nor that the overall operating system has Windows-level security.
