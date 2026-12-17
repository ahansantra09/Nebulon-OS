# Nebulon VM — persistent QEMU development machine

Version: 2.0.0 — source implementation; runtime validation pending.

QEMU boots directly from vm/Nebulon.img. It is one persistent raw GPT
disk with an EFI FAT32 partition (1 GiB, LBA 2048) and an NXFS SYSTEM
partition (24 GiB, LBA 2099200). Total image size is 26,844,611,072
bytes because exact partition sizes require alignment and GPT metadata.

NXFS is formatted in an exactly 24 GiB staging image before copying it
into SYSTEM. Deploy extracts only that bounded partition to staging,
copies files with nxfs_tool, then writes only those sectors back. This
prevents the NXFS file backend from consuming backup GPT sectors.

Persistent state:
- vm/Nebulon.img — actual QEMU boot disk
- vm/firmware/OVMF_VARS.fd — writable UEFI variables
- vm/tpm/state/ — swtpm TPM 2.0 identity and persistent objects
- vm/runtime/ — sockets, PID files, lock and logs (ephemeral)
- vm/build/ — host tools and temporary staging (disposable)

swtpm is the actual TPM 2.0 emulator, attached to QEMU through a TPM
CRB device. The old vm/tpm Ed25519 key-file utility is not used as a
TPM substitute. Normal starts preserve TPM state. Reset is explicit,
confirmation-gated, and does not erase disk or OVMF variables. swtpm
is not a physical TPM and cannot protect secrets from host root.

Commands:
- make -C vm image — create disk and NXFS only if disk is absent
- make -C vm format-system — explicitly reformat SYSTEM (destructive)
- make -C vm deploy — deploy EFI staging tree and signed NKRN/NBDRV
- make -C vm verify — validate GPT, EFI and SYSTEM
- make -C vm prepare / start / stop / status
- make -C vm reset-tpm — type RESET-TPM to replace TPM identity
- make -C vm clean — remove build/staging only

Defaults: x86-64 Q35, OVMF UEFI, 4 GiB RAM, 4 vCPUs, VirtIO block,
TPM-CRB, TCP serial at 127.0.0.1:4444. Configure NEB_OVMF_CODE,
NEB_OVMF_VARS_TEMPLATE, NEB_QEMU_ACCEL, NEB_QEMU_MEMORY,
NEB_QEMU_CPUS, NEB_QEMU_DISPLAY and NEB_SERIAL_PORT as needed.

No compile, tests, CI or QEMU run is claimed. Runtime validation remains
necessary on a host with QEMU, OVMF, swtpm, libfuse3 and NXFS tools.
