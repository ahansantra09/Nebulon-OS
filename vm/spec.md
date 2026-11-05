# Nebulon Engineering Specification (NES)

# Phase VM — VM Disk Image, EFI Partition Mount, Software Virtual TPM

Version: 1.1.0

Status: Implemented

Dependencies:

* Phase 4.6 — Master Boot Flow Specification (partition expectations
  of the boot chain are *not* modified by this phase)
* Host toolchain: C17 compiler, OpenSSL (SHA-256, CSPRNG, Ed25519),
  POSIX
* `vmfs` only: libfuse3 (`fuse3` dev package), the `fusermount3`
  helper and `/dev/fuse` at runtime

> **Scope.** This phase is host-side tooling only. It creates and
> verifies the development VM disk image, exposes the image's EFI
> partition as a real directory tree through a FUSE mount (`vmfs`),
> and holds the deliberately small software virtual TPM (a named-key
> store — **not** a hardware TPM). Nothing here runs inside Nebulon
> and nothing here is part of the boot chain. Only the EFI partition
> is ever mounted or written; SYSTEM stays raw and untouched.

---

# 1. Tools

| Tool | Purpose |
|---|---|
| `mkvmimg` | Create / verify / inspect `vm/Nebulon.img` |
| `vmfs` | Mount the image's EFI partition as a real directory (FUSE): `mount`, `umount`, `help` |
| `tpm` | Software virtual TPM: `key add`, `key list`, `key remove`, `verify` (NOT hardware) |

All three live in `vm/tools/<tool>/` (per-tool folder convention),
are built by `vm/Makefile`, and are installed into the
repository-root `tools/` directory by `make -C vm install`.

```
make -C vm tools      # build all three tools
make -C vm test       # build + run all three suites (tests/test_vm,
                      #   tests/test_vmfs, tests/test_tpm)
make -C vm image      # create vm/Nebulon.img if it does not exist
make -C vm install    # install mkvmimg, vmfs and tpm into tools/
```

Environment overrides (used by tests; defaults shown):

| Variable | Default | Meaning |
|---|---|---|
| `NEB_VTPM_DIR` | `./vm/tpm-state` | virtual TPM state directory |
| `TMPDIR` | `/tmp` | staging area for `vmfs` open files (unlinked immediately) |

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

`vmfs mount` refuses to attach anything until the image passes the
same layout read (`vmimg_info`: GPT headers, both partitions) and
the EFI region passes a writable FAT32 probe — a corrupt image is
never mounted.

The GPT written here is independently accepted by util-linux
`sfdisk -l` / `sfdisk -d` (cross-checked during development).

---

# 3. FAT32 volume operations (`vm/src/vmfat.c`)

Host-side, in-process — vmfat itself **never mounts anything**; the
FUSE layer (§4) sits above it. Scope and honest limits:

* 512-byte sectors; one volume per call; FAT32 only.
* Directory/file surface: list, stat, mkdir, remove file/dir,
  rename (with or without replacing the target), truncate, whole-
  buffer read/write, streamed fd-to-fd read/write (the API `vmfs`
  uses), set_mtime, fsstat.
* Long file names (LFN, ASCII only) with unique `NAME~n.EXT`
  8.3 aliases; directory creation on demand; lookups are
  case-insensitive while listings preserve the original case.
* Write model **"data first, publish last"**: allocate the cluster
  chain (FAT copy 1 then copy 2), write the payload, read it back
  and compare byte-for-byte, and only then create or update the
  directory entry. An interruption can leave *orphaned clusters*
  (a space leak, documented) but can never leave a half-written
  file visible under the final name.
* No chmod/attributes (FAT has none), no exFAT, no journaling.
  A power cut between the two FAT updates can diverge the copies
  (inherent FAT32 behaviour); recovery is a re-write, which
  re-allocates and re-publishes.
* Overwrite semantics: `vmfat_write_file` (whole-buffer API) with
  content identical to what is on disk is a no-op success
  (idempotent); different content is refused unless the caller
  passes `force`. The streamed `vmfat_write_file_from_fd` is
  explicit instead: without `allow_overwrite` an existing file is
  refused with `EEXIST`.
* `vmfat_truncate` growth zero-fills the extended region, so the
  new bytes read as zeros (POSIX) even when the extension stays
  inside the last cluster.

---

# 4. EFI partition mount (`vmfs`)

`vmfs` exposes the image's EFI partition as a real directory tree
through FUSE, so ordinary tools (`ls`, `cp`, `cat`, `mv`, `rm`,
`mkdir`, `truncate`, `df`) work on it directly. Only EFI is ever
mounted: SYSTEM stays raw — never formatted, never written.

## 4.1 Commands

```
vmfs mount [-f|-d] <image> <mountpoint>
vmfs umount <mountpoint>      (alias: unmount)
vmfs help
```

`mount` first reads the image layout (`vmimg_info`), finds the
`EFI` partition by name and probes it as a writable FAT32 volume —
a corrupt image is refused before anything is attached. It then
takes an exclusive `flock` on the image, so a second mount of the
same image fails with "already in use". The mount itself is
single-threaded (`-s`) with `fsname=vmfs,subtype=vmfs,
entry_timeout=0,attr_timeout=0,negative_timeout=0`: no attribute
or dentry caching, so changes are visible immediately. By default
the process daemonises; `-f` stays in the foreground, `-d` is
foreground plus a log line for every FUSE operation.

`umount` runs `fusermount3 -u` (falling back to `umount2`) and
fails honestly when the mountpoint is not mounted.

## 4.2 Write model (staging)

Every open file is staged in an unlinked `mkstemp` file under
`$TMPDIR` (fallback `/tmp`). The image is written only when the
file is flushed, fsynced or closed, through
`vmfat_write_file_from_fd(..., allow_overwrite=1)`. Handles track
`dirty` / `published` / `dead`:

* `getattr` serves the staging size for a dirty file and
  synthesises an entry for a file that has been created but not
  yet closed — so `open(O_CREAT)` succeeds and an open file is
  already visible in directory listings;
* an unlinked-but-open file keeps its content readable through the
  open descriptor until close, but its name is gone immediately
  and the close does not re-create it (`dead` handles never
  publish);
* after close, the bytes are in the image: the test suite proves
  this with direct `vmfat` reads that bypass the mount.

## 4.3 Honest limits

* Only the EFI partition is ever mounted, looked up by name;
  SYSTEM is untouched by design.
* FAT semantics apply: 2-second mtime granularity, case-insensitive
  names, no permissions (`chmod`/`chown` fail with `ENOSYS`;
  files read 0644, directories 0755), printable-ASCII names only.
* Writes are not journaled: a crash between the staging write and
  the publish can lose the final close; the worst case is orphaned
  clusters (§3), never a half-written file under its final name.
* A single mount owns the image (`flock`); the mount is
  single-threaded, so operations are serialised, not concurrent.
* `vmfs` requires libfuse3, the `fusermount3` helper and
  `/dev/fuse`; without them the test suite skips honestly instead
  of pretending to pass.

---

# 5. Tests (`make -C vm test` → `tests/test_vm` + `tests/test_vmfs` + `tests/test_tpm`)

## 5.1 VM master suite (`vm/tests/test_vm.c`, 106 checks)

Master suite `vm/tests/test_vm.c` (106 checks, all passing):
CRC-32 known-answer; GUID constants; geometry constants; path
validation matrix; image create/verify/info; sparse allocation;
GPT tamper detection (corrupted signature, dirty SYSTEM); FAT32
probe/write/read (nested LFN directories, multi-cluster chain,
idempotent rewrite, overwrite refusal and forced overwrite); and
the FAT32 operation surface — mkdir/stat/list with case-insensitive
lookup and case-preserving listings, streamed write/read,
overwrite refusal (`EEXIST`) and forced replacement, truncate
shrink and grow (grown bytes read as zeros) with its error codes,
rename within and across directories with `NOREPLACE`, removal
rules (`ENOTEMPTY`/`EISDIR`/`ENOTDIR`/`EBUSY`), mtime, `fsstat`
with free-space accounting, a 64 KiB streamed write verified
byte-for-byte, and the final invariants: SYSTEM still unformatted
and the GPT area byte-identical after every operation. All images
live under a per-run `mkdtemp` directory; the host's real disks
are never touched and the repository image is never used.

## 5.2 FUSE suite (`vm/tests/test_vmfs.c`, 49 checks)

`vm/tests/test_vmfs.c` (49 checks, all passing) drives the `vmfs`
binary as a child process against a fresh temporary image: CLI
surface, daemonised mount, refusal of a second mount of a locked
image, then real POSIX operations through the mountpoint (create,
read, append, `O_TRUNC`, `ftruncate` growth zeros, rename,
`utimensat`, `unlink`, `rmdir` rules, `chmod` → `ENOSYS`,
missing-file `ENOENT`, an open-but-unclosed file visible in
listings with its staging size) — every write proven to have
reached the image with direct `vmfat` reads that bypass the mount
— plus unmount/remount persistence, the honest failure of a second
umount, and a final `mkvmimg verify`. The suite skips (exit 0,
zero checks) when `/dev/fuse` or `fusermount3` is unavailable.

## 5.3 TPM suite

See §7 for `vm/tests/test_tpm.c` (115 checks).

---

# 6. Software virtual TPM (`tpm`)

A deliberately tiny named-key store, living in the same module as
the image and mount tools. Sources: `vm/src/vtpm.c` +
`vm/include/vtpm.h`, tool: `vm/tools/tpm/`.

## 6.1 What this is (and is not)

`tpm` is a **software emulator** of a small subset of TPM-like key
management. It is **not** hardware, and the tool says so in its help
text and on every `verify`:

- Keys are ordinary files in a private host directory. Anyone with
  file access (host administrator, backup agent, malware) can read
  or replace them.
- There is **no** attestation, **no** protection against a host
  attacker, and **no** secrecy beyond file permissions.
- It does **not** modify, extend or hook the boot chain; it never
  touches the firmware, the kernel or the VM image.

What it *does* provide:

| Property | How |
|---|---|
| Persistent named keys | text index + per-key files, atomic writes (tmp + rename) |
| Isolated state dir | `0700` directory + `0700` `keys/` subdir |
| Restrictive file modes | private `0600`, public `0644`, index `0600` — set *and checked* |
| Duplicate-name rejection | index scan before any write; nothing is written on rejection |
| Fail-safe on corruption | unparseable index ⇒ every operation fails with a clear error; no partial writes, no partial listings |
| Removal without dangling entries | the index is rewritten before the key files are unlinked |
| No secrets in output | key material is never printed; only names, SHA-256 fingerprints and timestamps (test-verified against the file bytes) |

## 6.2 Key material

One key type only: an **Ed25519 pair**, PKCS#8 PEM (same encoding
convention as `boot/key-management/security/common/tools/pem.c`).
There is no wrapping/unwrapping, no storage keys, no key hierarchy.

Key names: `[A-Za-z0-9._-]{1,64}`, no leading dot (no hidden files,
no path trickery — `/` and `..` are rejected by construction).

`key_id` follows the repository convention: first 8 bytes of
SHA-256 of the SubjectPublicKeyInfo DER, hex-encoded to 16
characters. It is a hash, not material.

## 6.3 State layout

```
<state dir>/index                  name|key_id|created       (0600)
<state dir>/keys/                                               (0700)
<state dir>/keys/<name>.priv.pem   Ed25519 private           (0600)
<state dir>/keys/<name>.pub.pem    Ed25519 public            (0644)
```

State directory: env `NEB_VTPM_DIR`, default `./vm/tpm-state`.

Index rules (all enforced on load; any violation ⇒ "state corrupt"):

- exactly 3 `|`-separated fields per line;
- key_id exactly 16 lowercase hex characters;
- `created` non-empty and shorter than 32 bytes;
- names re-validated against the character rules;
- no name listed twice.

## 6.4 Commands

```
tpm key add <name>
tpm key list
tpm key remove <name>
tpm verify
tpm help
```

- `key add` — generates the pair, writes `keys/<name>.priv.pem`
  (0600) and `keys/<name>.pub.pem` (0644), then appends the index
  record atomically. Duplicate names are rejected without touching
  the store; a failed index write rolls the key files back.
  Missing/invalid arguments ⇒ usage, exit 1.
- `key list` — names, fingerprints, timestamps. A corrupt store
  yields an error, never a partial list. Never creates the store.
- `key remove` — rewrites the index first (a crash can only orphan
  key files, never leave an index entry whose files are gone), then
  unlinks both PEM files. Unknown or invalid names are refused
  without touching the store.
- `verify` — whole-store health check: the directory exists and is
  a directory, permissions are not wider than 0700/0600, the index
  parses, and every listed key file exists with the right mode.
  Exit 0 healthy, 1 otherwise (including "no store yet"). Prints
  the software-emulator disclaimer first.

## 6.5 Honest guarantees and limits

Guaranteed:

- Rejected operations write nothing (duplicate names, validation
  failures, corrupt stores, uncreatable state paths).
- Corrupted stores fail closed: clear error, no guessing, no silent
  repair, no partial inventory.
- Key material never appears in any output stream (test-verified by
  scanning every byte the tool ever printed against the actual PEM
  bodies).
- Permissions are created restrictive (0700/0600/0644) and
  *checked*: wider ⇒ `verify` fails with the exact reason.
- The boot chain and the VM image are untouched by this module.

Explicitly **not** guaranteed:

- No protection against a host attacker (root or malware with file
  access wins completely — they can replace keys, the index, or the
  tool itself).
- No attestation, no sealing to platform state, no PCRs.
- No key hierarchy (EK/SRK/Seal), no NV indexes, no HMAC sessions,
  no protected export, no wrap layer — this is a named-key store,
  nothing more.
- No protection against power-loss mid-add beyond atomic file
  replaces: an interrupted `add` either leaves no trace or leaves
  the new key present with its index record; an interrupted
  `remove` can leave orphan key files (invisible to the index,
  harmless).
- Permission *enforcement* (that a non-root attacker cannot read
  0600 files) is not testable in a root test environment — only the
  *reporting* of wrong modes is exercised.

---

# 7. TPM tests (`make -C vm test` → `tests/test_tpm`)

`vm/tests/test_tpm.c` (115 checks, all passing) runs entirely
against temporary directories under `/tmp/opencode` via
`NEB_VTPM_DIR`; it never touches the repository, the VM image or
the boot chain. Coverage: help/verify wording (software /
NOT hardware / boot chain / host-attacker disclaimers), file modes
(0700/0600/0644), index record shape (3 fields, 16 hex chars),
duplicate rejection with a no-write proof, name validation,
permission-widening reports (state dir, keys dir, private key,
index), corrupt-index fail-safe for verify/list/add/remove,
duplicated-index-record detection, missing-key-file detection,
remove semantics (files gone, index updated, unknown/invalid names
refused, a removed name reusable), uncreatable state path (file in
the way), persistence across processes, default-directory
behaviour, the CLI surface, and a final scan of every byte ever
printed by the tool against the actual PEM bodies.
