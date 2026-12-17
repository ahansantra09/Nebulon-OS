#!/usr/bin/env bash
# Boot deployment coordinator.
# Each file format owns its deployment logic; this script only orders calls.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${IMAGE:-$ROOT/vm/Nebulon.img}"
EFI_STAGE="${EFI_STAGE:-$ROOT/boot/build/mnt_efi/EFI}"

[[ -s "$IMAGE" ]] || {
  echo "ERROR: target disk image not found: $IMAGE" >&2
  echo "Create it with the manual Create Nebulon Disk Image workflow first." >&2
  exit 2
}

export IMAGE EFI_STAGE NEBULON_IMAGE="$IMAGE"

echo "[1/3] NBT deployment"
bash "$ROOT/boot/nbt/deploy.sh"

echo "[2/3] NBM deployment"
bash "$ROOT/boot/nbm/deploy.sh"

echo "[3/3] NCFG deployment"
bash "$ROOT/boot/ncfg/deploy.sh"

echo "Boot-format staging completed in: $EFI_STAGE"
