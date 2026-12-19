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

echo "[1/4] NBT deployment"
bash "$ROOT/boot/nbt/deploy.sh"

echo "[2/4] NBM deployment"
bash "$ROOT/boot/nbm/deploy.sh"

echo "[3/4] NCFG deployment"
bash "$ROOT/boot/ncfg/deploy.sh"

echo "[4/4] NBA deployment"
# Prefer a newly uploaded root-level 2K MP4 when present. Explicit NBA_SOURCE
# supplied by a caller always takes precedence; signing/verification remains
# inside boot/nba/deploy.sh.
if [[ -z "${NBA_SOURCE:-}" && -s "$ROOT/928998444_1797437099092845-overlay_2K_upscaled.mp4" ]]; then
  export NBA_SOURCE="$ROOT/928998444_1797437099092845-overlay_2K_upscaled.mp4"
fi
if [[ -n "${NBA_SOURCE:-}" ]]; then
  echo "NBA source selected: $NBA_SOURCE"
  ffprobe -v error -select_streams v:0 \
    -show_entries stream=codec_name,width,height,avg_frame_rate,r_frame_rate \
    -show_entries format=duration,size -of default=noprint_wrappers=1 "$NBA_SOURCE"
fi
bash "$ROOT/boot/nba/deploy.sh"

# Provision the NVTX HMAC key only after the device-bound TPM public key exists.
# Preserve an existing envelope on upgrades so authenticated logs remain verifiable.
if [[ -n "${NEB_DEVICE_PUBLIC_KEY:-}" ]]; then
  [[ -s "$NEB_DEVICE_PUBLIC_KEY" ]] || {
    echo "ERROR: NEB_DEVICE_PUBLIC_KEY is missing or empty." >&2
    exit 2
  }

  NVTX_KEY_FILE="$EFI_STAGE/NEBULON/crypto/nvtx-integrity.nvk"
  NVTX_TMP_DIR="$(mktemp -d)"
  trap 'rm -rf "$NVTX_TMP_DIR"' EXIT

  make -C "$ROOT/crypto/key-management" all
  openssl pkey -pubin -in "$NEB_DEVICE_PUBLIC_KEY" -outform DER \
    | openssl dgst -sha256 -binary > "$NVTX_TMP_DIR/device-id.digest"
  head -c 16 "$NVTX_TMP_DIR/device-id.digest" > "$NVTX_TMP_DIR/device-id.bin"
  od -An -tx1 -v "$NVTX_TMP_DIR/device-id.bin" \
    | tr -d ' \n' > "$NVTX_TMP_DIR/device-id.hex"

  if [[ -e "$NVTX_KEY_FILE" ]]; then
    [[ "$(wc -c < "$NVTX_KEY_FILE")" -eq 404 ]] || {
      echo "ERROR: existing NVTX integrity envelope has an invalid size." >&2
      exit 2
    }
    [[ "$(head -c 4 "$NVTX_KEY_FILE")" == "NVK1" ]] || {
      echo "ERROR: existing NVTX integrity envelope has an invalid magic." >&2
      exit 2
    }
    dd if="$NVTX_KEY_FILE" bs=1 skip=4 count=16 status=none \
      | cmp -s - "$NVTX_TMP_DIR/device-id.bin" || {
        echo "ERROR: existing NVTX integrity envelope belongs to a different TPM identity." >&2
        exit 2
      }
    echo "Existing NVTX integrity envelope matches this device; preserving it."
  else
    bash "$ROOT/crypto/key-management/encryption/provision-nvtx-integrity-key.sh" \
      "$NEB_DEVICE_PUBLIC_KEY" "$NVTX_TMP_DIR/device-id.hex" "$NVTX_KEY_FILE"
    [[ -s "$NVTX_KEY_FILE" ]] || {
      echo "ERROR: NVTX integrity envelope was not created." >&2
      exit 2
    }
    echo "TPM-wrapped NVTX integrity envelope provisioned."
  fi
else
  echo "WARNING: no NEB_DEVICE_PUBLIC_KEY supplied; NVTX authenticated logging is not provisioned."
fi

echo "Boot-format staging completed in: $EFI_STAGE"
