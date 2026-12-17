#!/usr/bin/env bash
# Top-level boot deployment coordinator. Format-specific work belongs to
# each module's deploy.sh; this script only orders them and writes the disk.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${IMAGE:-$ROOT/vm/Nebulon.img}"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"

export IMAGE EFI_STAGE

[[ -s "$IMAGE" ]] || { echo "ERROR: target disk image not found: $IMAGE" >&2; exit 2; }

echo "[1/5] Build boot modules and tools"
NEBULON_IMAGE="$IMAGE" make -C "$ROOT/boot" all

echo "[2/5] Deploy NBT"
"$ROOT/boot/nbt/deploy.sh"

echo "[3/5] Deploy NBM"
"$ROOT/boot/nbm/deploy.sh"

echo "[4/5] Deploy NCFG and NBA"
"$ROOT/boot/ncfg/deploy.sh"
"$ROOT/boot/nba/deploy.sh"

echo "[5/5] Write the assembled EFI tree and system payloads to the image"
[[ -d "$EFI_STAGE" ]] || { echo "ERROR: module deployment did not create EFI staging tree: $EFI_STAGE" >&2; exit 1; }
make -C "$ROOT/vm" deploy IMAGE="$IMAGE"

echo "Boot deployment completed: $IMAGE"
