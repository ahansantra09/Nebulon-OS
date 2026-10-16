# Nebulon-OS Boot Flow

## Overview

Nebulon-OS uses a Windows-style two-stage UEFI boot architecture.
The firmware loads a thin transferer, which loads the full nebuloader,
which resolves boot configuration and executes a boot module (NBM),
which loads the kernel and drivers from an NXFS partition.

## Boot Chain

```
UEFI Firmware
  └─ BOOTX64.EFI (transferer)
       └─ nebuloader.efi (stage 2)
            └─ NBM (Nebulon_OS.nbm)
                 └─ kernel (nbkrnl.nkrn)
```

## Stage 1 — Transferer

**File:** `\EFI\BOOT\BOOTX64.EFI`

The UEFI firmware loads this as the default boot entry. It is a minimal
EFI application (~60 KB) that does one thing: load and start
`\EFI\NEBULON\nebuloader.efi` from the same ESP via `BS->LoadImage()`
and `BS->StartImage()`. Produces no screen output. If `nebuloader.efi`
is missing, the firmware handles the error.

## Stage 2 — Nebuloader

**File:** `\EFI\NEBULON\nebuloader.efi`

Full boot manager (~145 KB). Responsibilities:

1. Opens the ESP filesystem and initializes the NVTX boot log
   (`\EFI\NEBULON\log\Boot.nvtx`).
2. Reads and parses the Nebulon Boot Table (`\EFI\NEBULON\nebulon.nbt`).
3. Finds the boot entry with `priority == 1` (the default boot target).
4. Reads and verifies the NCFG configuration file for that entry
   (`\EFI\NEBULON\Configuration\{GUID}.ncfg`). The `NEB_SIG_BLOCK`
   trailer is checked with `neb_verify_ncfg` against the embedded
   `NCFG_TRUSTED_PUBKEY` — a signature failure halts the boot
   (fail-closed); a missing or unparseable file stays soft.
5. Evaluates the boot decision (see below).
6. Loads and executes the NBM module specified by the NBT entry.
7. Calls `NvtxShutdown()` to flush remaining log events.

### Boot Decision

The nebuloader checks the NCFG `[Boot]` section:

| Condition | Action |
|-----------|--------|
| `fail >= 3` | Boot recovery NBM (`Recovery.nbm`) |
| `boot = "recovery"` | Boot recovery NBM |
| `boot = "special"` | Parse `special` field as GUID, find that entry in NBT, recurse (max depth 64) |
| `boot = "normal"` (or empty) | Load the NBM path from the NBT entry |

Before loading the NBM, the fail counter is incremented (`fail + 1`).
If the NBM succeeds (returns to nebuloader or calls ExitBootServices),
the fail counter is reset to 0.

### NBM Context

The nebuloader populates an `NBM_CONTEXT` struct and passes it to
`nbm_main()`:

| Field | Source |
|-------|--------|
| `ImageHandle` | UEFI image handle |
| `SystemTable` | EFI System Table |
| `entry_id[16]` | NBT entry GUID bytes |
| `ncfg_path[128]` | `\EFI\NEBULON\Configuration\{GUID}.ncfg` (wide) |
| `NvtxLog` | NVTX log callback (NULL-safe) |
| `NvtxLogFail` | NVTX logfail callback (NULL-safe) |
| `NvtxShutdown` | NVTX shutdown callback (NULL-safe) |

## NBM — Nebulon Boot Module

**File:** `\EFI\NEBULON\manifest\{GUID}.nbm`

The NBM is the final UEFI-stage component. It loads the kernel and
drivers from the NXFS partition, collects firmware information, calls
`ExitBootServices`, and jumps to the kernel.

### NBM Steps

| Step | Description |
|------|-------------|
| 1 | Find NXFS partition (partition 2) via Block I/O protocol, read GPT, match type GUID |
| 2 | Read NVL header from sector 0 of the NXFS partition |
| 3 | Resolve kernel path (`/Nebulon/System32/nbkrnl.nkrn`) via NXFS MFT traversal |
| 4 | Read kernel file from NXFS into pool-allocated buffer |
| 4.5 | Read nxfs.nbdrv from NXFS (`/Nebulon/System32/drivers/nxfs.nbdrv`) |
| 4.6 | Read 9 additional .nbdrv drivers from NXFS (npci, nlog, nahci, nstorport, nstorage, ndisk, npartmgr, nvolmgr, nmount) |
| 4.7 | Migrate all driver data to `EfiLoaderData` (single `AllocatePages` call — must happen before `GetMemoryMap`) |
| 5 | Parse kernel as ELF64, apply R_X86_64_RELATIVE relocations, reallocate buffer if needed |
| 6 | Get framebuffer info from GOP |
| 7 | Find ACPI RSDP from UEFI configuration tables |
| 8 | Get UEFI memory map |
| 9 | Build `NKRN_BOOT_CONTEXT` (memory map, RSDP, framebuffer, kernel, drivers) |
| 10 | Call `ExitBootServices` |
| 11 | Jump to kernel entry point |

### NKRN Boot Context

Passed to the kernel via register `rdi`:

| Field | Description |
|-------|-------------|
| `memory_map` | Pointer to UEFI memory map |
| `memory_map_entries` | Number of memory map entries |
| `rsdp_address` | ACPI RSDP physical address |
| `framebuffer_address` | Linear framebuffer base |
| `framebuffer_width/height/pitch/format` | Display info |
| `kernel_address` | Kernel ELF buffer address |
| `kernel_size` | Kernel buffer size |
| `nxfs_nbdrv_address/size` | NXFS driver binary |
| `driver_list_address` | Pointer to `NKRN_DRIVER_ENTRY` array in `reserved[]` |
| `driver_list_count` | Number of driver entries |

### Driver List Entries

Each entry (72 bytes) contains:

| Field | Size | Description |
|-------|------|-------------|
| `address` | 8 | Driver binary address (in `EfiLoaderData`) |
| `size` | 8 | Driver binary size |
| `name` | 56 | Driver name (null-terminated) |

## Kernel

**File:** `/Nebulon/System32/nbkrnl.nkrn` (ELF64, PIE, linked at 0x100000)

### Kernel Steps

| Step | Description |
|------|-------------|
| 0 | Entry point verification |
| 1 | Install minimal IDT (256 vectors → `cli; hlt` stubs) |
| 2 | Initialize kernel lock |
| 3 | Initialize driver manager |
| 4 | Initialize I/O manager |
| 5 | Populate `NB_KERNEL_IFACE` (log, alloc, lock, time, I/O, MMIO, physical mapping) |
| 6 | Read boot info from `NKRN_BOOT_CONTEXT` |
| 7 | Initialize kernel heap |
| 8 | Initialize IDE block I/O (port I/O to 0x1F0/0x170) |
| 9 | Enumerate PCI bus |
| 10 | Load and initialize all drivers (nxfs + 9 extra) |
| 11 | Report initialization complete |

### Driver Loading (Kernel Side)

1. Load `nxfs.nbdrv` from `BootContext.nxfs_nbdrv_address` (ELF64 parser, PLT/GOT resolver, call `nb_driver_entry`)
2. For each entry in `BootContext.driver_list_address[0..count]`:
   - Parse ELF64, resolve PLT/GOT symbols
   - Call `nb_driver_entry(driver_object, kernel_iface)`
3. All drivers must return `NB_STATUS_SUCCESS` or are marked failed

## File Layout on EFI System Partition

```
\EFI\BOOT\BOOTX64.EFI                         ← Stage 1
\EFI\NEBULON\nebuloader.efi                    ← Stage 2
\EFI\NEBULON\nebulon.nbt                       ← Boot table
\EFI\NEBULON\manifest\{GUID}.nbm               ← Boot module
\EFI\NEBULON\manifest\Recovery.nbm             ← Recovery module
\EFI\NEBULON\Configuration\{GUID}.ncfg         ← Configuration
\EFI\NEBULON\log\Boot.nvtx                     ← Boot log
```

## NXFS Partition Layout

```
/Nebulon/System32/nbkrnl.nkrn                  ← Kernel (ELF64)
/Nebulon/System32/drivers/nxfs.nbdrv            ← NXFS driver
/Nebulon/System32/drivers/npci.nbdrv            ← PCI driver
/Nebulon/System32/drivers/nlog.nbdrv            ← Logging driver
/Nebulon/System32/drivers/nahci.nbdrv           ← AHCI driver
/Nebulon/System32/drivers/nstorport.nbdrv       ← Storage port driver
/Nebulon/System32/drivers/nstorage.nbdrv        ← Storage driver
/Nebulon/System32/drivers/ndisk.nbdrv           ← Disk driver
/Nebulon/System32/drivers/npartmgr.nbdrv        ← Partition manager
/Nebulon/System32/drivers/nvolmgr.nbdrv         ← Volume manager
/Nebulon/System32/drivers/nmount.nbdrv          ← Mount driver
```

## Disk Image

| Partition | Type | Size | Content |
|-----------|------|------|---------|
| 1 | FAT32 (EFI) | 1 GB | ESP — BOOTX64.EFI, nebuloader, NBT, NBM, NCFG |
| 2 | NXFS | ~25 GB | Kernel, drivers |

## Recovery Mechanism

The NCFG file tracks a `fail` counter. Each boot attempt increments
it before loading the NBM — the counter lives in the mutable region
of the signed configuration (`Boot.fail`, flagged `NCFG_KEY_MUTABLE`),
so the in-place patch plus a CRC refresh leaves the `NEB_SIG_BLOCK`
signature valid. If the NBM succeeds, the counter resets
to 0. If the counter reaches 3, the nebuloader loads `Recovery.nbm`
instead of the normal boot module.
