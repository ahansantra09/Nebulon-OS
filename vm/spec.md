# Nebulon Engineering Specification (NES)

# Phase VM — VM Disk Image, Deferred Job Queue

Version: 1.0.0

Status: Implemented

Dependencies:

* Phase 4.6 — Master Boot Flow Specification (partition expectations
  of the boot chain are *not* modified by this phase)
* Host toolchain: C17 compiler, OpenSSL (SHA-256, CSPRNG), POSIX

> **Scope.** This phase is host-side tooling only. It creates and
> verifies the development VM disk image, and provides the deferred
> job queue that stages host-file → virtual-partition copies.
> Nothing here runs inside Nebulon, nothing here is part of the
> boot chain, and nothing here ever mounts a partition.

---

# 1. Tools

| Tool | Purpose |
|---|---|
| `mkvmimg` | Create / verify / inspect `vm/Nebulon.img` |
| `job` | Deferred job queue: `queue`, `push`, `list`, `clear` |

Both live in `vm/tools/<tool>/` (per-tool folder convention), are
built by `vm/Makefile`, and are installed into the repository-root
`tools/` directory by `make -C vm install`.

```
make -C vm tools      # build both tools
make -C vm test       # build + run the master suite (tests/test_vm)
make -C vm image      # create vm/Nebulon.img if it does not exist
make -C vm install    # install mkvmimg + job into tools/
```

Environment overrides (used by tests; defaults shown):

| Variable | Default | Meaning |
|---|---|---|
| `NEBVM_QUEUE_DIR` | `./vm/queue` | queue state directory |
| `NEBVM_IMAGE` | `./vm/Nebulon.img` | image targeted by `job push` |

---

# 2. Disk image (`vm/Nebulon.img`)

## 2.1 Capacity decision (user-recorded)

The original requirement — capacity **exactly** 25 GiB holding
partitions of **exactly** 1 GiB + 24 GiB — is geometrically
impossible under GPT: the two partition sizes already consume the
whole 25 GiB, leaving zero sectors for the protective MBR, the
primary/backup GPT headers and their 16 KiB entry arrays. This was
reported to the user, who chose:

> **Grow the image to fit the exact partition sizes.**

The image is therefore 25 GiB + 1 MiB alignment gap + 65 sectors of
GPT overhead:

```
capacity     26,844,611,072 bytes  (52,430,881 sectors)
LBA 0                    protective MBR (one 0xEE entry)
LBA 1                    primary GPT header
LBA 2..33                primary entry array (128 x 128 B)
LBA 2048                 EFI first LBA        (1 MiB aligned)
LBA 2099199              EFI last LBA         (exactly 1 GiB)
LBA 2099200              SYSTEM first LBA     (1 MiB aligned)
LBA 52430847             SYSTEM last LBA      (exactly 24 GiB)
LBA 52430848..52430879   backup entry array
LBA 52430880             backup GPT header
```

Header/entry CRC-32s (polynomial 0xEDB88320, known-answer
`"123456789"` → 0xCBF43926) are computed per the UEFI GPT
specification. Disk and partition GUIDs come from OpenSSL
`RAND_bytes`. The image is created **sparse**: only GPT metadata
and the FAT32 EFI volume are allocated (~1.1 MiB physical on a
normal filesystem).

## 2.2 Partitions

| ID | Size | Type GUID | Filesystem |
|---|---:|---|---|
| `EFI` | exactly 1 GiB | `C12A7328-F81F-11D2-BA4B-00A0C93EC93B` (ESP) | FAT32, formatted at creation |
| `SYSTEM` | exactly 24 GiB | `FF7308C8-3D75-497F-B618-08948737D60B` (Nebulon) | **none — never formatted** |

The SYSTEM type GUID was **invented for this project** on explicit
user request: no Nebulon GPT partition GUID existed in any
specification (checked `boot/spec.md`, `boot/guidelines.md`, and
`docs/nes_v1_0/` NVD/NVDX/NFFU). The value is a v4-UUID-shaped
constant (version nibble 4, variant `b`), generated 2026-10-16 and
pinned by the master test; it is defined once in
`vm/include/vmimg.h` (`VMIMG_GUID_SYSTEM`) and recorded here.

`mkvmimg create`:

* writes the sparse file and both GPT sides;
* formats the EFI region as FAT32 **in place, without mounting**
  (8 KiB clusters, 2 FATs, FSInfo + backup boot sector, volume
  label `NEBULON EFI`);
* writes **nothing** into SYSTEM — it stays a hole that reads as
  zeros, which is exactly what "unformatted" means here.

No files are copied into either partition during initialization.

## 2.3 Verification (`mkvmimg verify`)

`vmimg_verify()` checks, in order: exact capacity; protective MBR
type 0xEE; both GPT signatures, header CRCs, header chain
(current/backup/entry-LBA links); entry-array CRC; exactly two
partitions; ESP type GUID with exactly 1 GiB at LBA 2048; Nebulon
SYSTEM type GUID with exactly 24 GiB at LBA 2099200; 1 MiB
alignment of both; partition names `EFI` and `SYSTEM`; the EFI
region really is FAT32 (probe); the SYSTEM region's first and last
MiB are all zeros. Exit 0 = valid, 1 = invalid with the reason.

`job push` runs the same verification before writing anything.

The GPT written here is independently accepted by util-linux
`sfdisk -l` / `sfdisk -d` (cross-checked during development).

---

# 3. FAT32 writer (`vm/src/vmfat.c`)

Host-side, in-process, **never mounts anything**. Scope and honest
limits:

* 512-byte sectors; one volume per call; FAT32 only.
* Long file names (LFN, ASCII only) with unique `NAME~n.EXT`
  8.3 aliases; directory creation on demand.
* Write model **"data first, publish last"**: allocate the cluster
  chain (FAT copy 1 then copy 2), write the payload, read it back
  and compare byte-for-byte, and only then create or update the
  directory entry. An interruption can leave *orphaned clusters*
  (a space leak, documented) but can never leave a half-written
  file visible under the final name.
* No deletion API, no chmod/attributes, no exFAT, no journaling.
  A power cut between the two FAT updates can diverge the copies
  (inherent FAT32 behaviour); recovery is a re-push, which
  re-allocates and re-publishes.
* Overwrite semantics: writing content identical to what is on disk
  is a no-op success (idempotent); different content is refused
  unless the caller passes the force flag.

---

# 4. Deferred job queue (`job`)

## 4.1 Commands

```
job queue [--force] <src-abs-path> <EFI|SYSTEM> <dst-abs-path>
job push
job list
job clear
```

`queue` records metadata only — it never opens the image. `push`
is the only command that executes queued jobs. `list` shows jobs
and their (computed) states; `clear` removes `SUCCEEDED` and
`FAILED` jobs.

Both paths are Linux host paths; the destination is a path *inside*
the named virtual partition and is never a host mount path.

## 4.2 Storage

Default `./vm/queue` (env `NEBVM_QUEUE_DIR`), mode 0700:

```
<dir>/state            next job id
<dir>/job-000001.job   one key=value record per job
```

Every store is atomic (write `*.tmp` + `rename`), so a killed
process never leaves a torn record. A record holds: id, stored
state, partition, normalized destination, source path, source size,
source `mtime_ns`, source SHA-256, force flag, superseded-by id,
error text. Records survive process death (tested).

## 4.3 Destination identity and validation

Identity is the pair **(partition ID, normalized destination
path)**; `EFI + /a/b` and `SYSTEM + /a/b` are different
destinations (tested). Normalization collapses `//` and strips one
trailing `/`; relative paths, `.`/`..` components, traversal,
empty components, control characters, non-ASCII bytes and
FAT-invalid characters (`\ : * ? " < > |`) are rejected, as are
components > 255 bytes and depth > 64.

## 4.4 States

Stored: `QUEUED`, `RUNNING`, `SUCCEEDED`, `FAILED`. Computed at
load: `READY` (sole candidate, or the single `--force` winner of a
destination group), `CONFLICT` (a destination has ≥ 2 different
payloads and no single `--force` winner). Computed states are never
persisted (persisting one would corrupt the store; `job_save`
canonicalizes them back to `QUEUED`).

## 4.5 Duplicate and force rules

1. Identical content (same SHA-256) to the same destination is
   deduplicated at queue time — including when the source *paths*
   differ; re-queueing with `--force` upgrades the existing
   candidate's force flag instead of creating a duplicate.
2. Different content to the same destination is never overwritten
   silently: the group becomes `CONFLICT` and `push` aborts with
   the full candidate list (paths, sizes, SHA-256s) before writing
   anything.
3. A single `--force` candidate wins its destination; the losers
   are marked superseded by that job id and are not executed.
4. Two or more `--force` candidates with different content on one
   destination make `push` present the candidates (id, source,
   size, SHA-256, mtime) and require an explicit numeric selection
   on stdin; EOF/invalid input aborts with nothing written.
5. Superseded marks are dropped automatically when the winning job
   disappears (e.g. after `job clear`), so losing candidates become
   available again.

## 4.6 Push pipeline

`job push` executes exactly this order and aborts safely before
writing when any step fails:

1. Load the queue, drop stale superseded marks, compute states,
   print the complete plan.
2. Resolve conflicts: interactive selection for ≥ 2 force
   candidates (step 4 of the rules); unresolved conflicts abort.
3. Re-validate every selected job's source: still a readable
   regular file; size, `mtime_ns` and SHA-256 identical to the
   recorded values. A *planned* (`QUEUED`) job with a drifted
   source is recorded `FAILED` ("source changed after queueing")
   and the whole push aborts with nothing written. A `FAILED`
   retry whose source drifted is dropped from that push with a
   recorded error (it cannot be a valid retry) and the remaining
   plan proceeds.
4. Verify the image (`vmimg_verify`, §2.3) and probe the EFI
   FAT32 writer. A failed image verification aborts everything.
5. Execute each winning job exactly once, in job-id order:
   persist `RUNNING`, write through the FAT32 writer (force flag
   from the job), read the file back from the image and compare,
   persist `SUCCEEDED`; on error persist `FAILED` with the message
   and continue with the remaining jobs (partial failure is
   reported, not fatal to the other jobs).
6. Report the summary: `N succeeded, M failed, K skipped`. Exit 0
   only when everything executed succeeded and nothing was
   skipped.

`SYSTEM` jobs are **never executed**: there is no filesystem
writer for SYSTEM and the partition must remain unformatted. They
are reported `SKIPPED … no filesystem writer` and stay `QUEUED`
(retryable once a writer legitimately exists). `push` exits 1 when
anything was skipped or failed. The tool does not invent a
filesystem and never formats SYSTEM.

## 4.7 Guarantees (honest)

* No write happens before the whole plan validates — a single bad
  job prevents every write in that push.
* Each winning job is written exactly once per push; `SUCCEEDED`
  jobs are never re-executed; `RUNNING` records (killed push) are
  retried idempotently (identical on-disk content is a no-op).
* Different on-disk content at a destination is refused unless the
  job carries `--force`; overwrites, when forced, are reported.
* This is **not** full transactionality: FAT32 has no journal, an
  interrupted write can leak orphan clusters, and two or more
  successful writes in one push are not atomic as a group. The
  failure state of every job is recorded and recoverable (`list`,
  retry by re-pushing, `clear` to forget).

---

# 5. Tests (`make -C vm test` → `tests/test_vm`)

Master suite `vm/tests/test_vm.c` (123 checks, all passing):
CRC-32 known-answer; GUID constants; geometry constants; path
normalization/rejection matrix; image create/verify/info; sparse
allocation; GPT tamper detection (corrupted signature, dirty
SYSTEM); FAT32 probe/write/read (nested LFN directories,
multi-cluster chain, idempotent rewrite, overwrite refusal and
forced overwrite); queue validation; queueing-does-not-touch-the-
image (fingerprint before/after); queue survival across processes;
EFI push + SYSTEM skip; partition-scoped destination identity;
deduplication; force precedence; two-force interactive resolution
(both abort and selection paths); stale-source detection; whole-
plan pre-flight; interrupted (`RUNNING`) push recovery; on-disk
overwrite protection; safe retry after `FAILED`. All images and
queues live under a per-run `mkdtemp` directory; the host's real
disks are never touched and the repository image is never used.
