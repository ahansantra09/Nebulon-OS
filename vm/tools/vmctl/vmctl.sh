#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)"
DISK="$ROOT/vm/Nebulon.img"; RUN="$ROOT/vm/runtime"
STATE="$ROOT/vm/tpm/state"; FW="$ROOT/vm/firmware"
VARS="$FW/OVMF_VARS.fd"; QPID="$RUN/qemu.pid"; TPID="$RUN/swtpm.pid"
SOCK="$RUN/swtpm.sock"
mkdir -p "$RUN" "$STATE" "$FW"
die(){ echo "vmctl: $*" >&2; exit 1; }
code(){ if [[ -n "${NEB_OVMF_CODE:-}" && -s "$NEB_OVMF_CODE" ]]; then echo "$NEB_OVMF_CODE"; return; fi
 for p in /usr/share/edk2/x64/OVMF_CODE.fd /usr/share/edk2/x64/OVMF_CODE.4m.fd /usr/share/OVMF/OVMF_CODE.fd /usr/share/OVMF/OVMF_CODE_4M.fd; do [[ -s "$p" ]] && { echo "$p"; return; }; done
 die "OVMF_CODE missing; set NEB_OVMF_CODE"; }
template(){ if [[ -n "${NEB_OVMF_VARS_TEMPLATE:-}" && -s "$NEB_OVMF_VARS_TEMPLATE" ]]; then echo "$NEB_OVMF_VARS_TEMPLATE"; return; fi
 for p in /usr/share/edk2/x64/OVMF_VARS.fd /usr/share/edk2/x64/OVMF_VARS.4m.fd /usr/share/OVMF/OVMF_VARS.fd /usr/share/OVMF/OVMF_VARS_4M.fd; do [[ -s "$p" ]] && { echo "$p"; return; }; done
 die "OVMF_VARS missing; set NEB_OVMF_VARS_TEMPLATE"; }
running(){ [[ -s "$QPID" ]] && kill -0 "$(cat "$QPID")" 2>/dev/null; }
stopped(){ if running; then die "QEMU is running; stop it before modifying disk state."; fi; return 0; }
prepare(){ command -v qemu-system-x86_64 >/dev/null || die "install QEMU";
 command -v swtpm_setup >/dev/null || die "install swtpm-tools";
 [[ -s "$VARS" ]] || install -m 0600 "$(template)" "$VARS"
 echo "OVMF: $(code)"; echo "Persistent VARS: $VARS"; echo "Persistent TPM state: $STATE"; }
start(){ [[ -s "$DISK" ]] || die "run make -C vm image first"; stopped
 command -v qemu-system-x86_64 >/dev/null || die "install QEMU"; command -v swtpm >/dev/null || die "install swtpm"
 [[ -s "$VARS" ]] || install -m 0600 "$(template)" "$VARS"
 exec 9>"$RUN/vm.lock"; flock -n 9 || die "VM already controlled by another process"
 rm -f "$SOCK" "$SOCK.ctrl"
 if [[ ! -s "$STATE/tpm2-00.permall" ]]; then
  [[ -z "$(find "$STATE" -mindepth 1 -maxdepth 1 -print -quit)" ]] || die "TPM state is nonempty but uninitialized; inspect before reset"
  swtpm_setup --tpm2 --tpmstate "$STATE"; chmod 0700 "$STATE"
 fi
 swtpm socket --tpmstate "dir=$STATE" --server "type=unixio,path=$SOCK" --ctrl "type=unixio,path=$SOCK.ctrl" --tpm2 --flags not-need-init,startup-clear &
 local tp=$!; echo "$tp" > "$TPID"
 for _ in $(seq 1 100); do [[ -S "$SOCK" ]] && break; sleep .1; done
 [[ -S "$SOCK" ]] || die "swtpm socket did not start"
 qemu-system-x86_64 -name Nebulon-OS -machine q35,accel="${NEB_QEMU_ACCEL:-tcg}" -cpu max -smp "${NEB_QEMU_CPUS:-4}" -m "${NEB_QEMU_MEMORY:-4G}" \
  -drive "if=pflash,unit=0,format=raw,readonly=on,file=$(code)" -drive "if=pflash,unit=1,format=raw,file=$VARS" \
  -drive "if=none,id=nebdisk,format=raw,file=$DISK" -device virtio-blk-pci,drive=nebdisk,bootindex=1 \
  -chardev "socket,id=chrtpm,path=$SOCK" -tpmdev emulator,id=tpm0,chardev=chrtpm -device tpm-crb,tpmdev=tpm0 \
  -serial "tcp:127.0.0.1:${NEB_SERIAL_PORT:-4444},server=on,wait=off" -display "${NEB_QEMU_DISPLAY:-gtk}" -no-reboot &
 local qp=$!; echo "$qp" > "$QPID"; echo "QEMU PID $qp; serial tcp://127.0.0.1:${NEB_SERIAL_PORT:-4444}"
 cleanup(){ rm -f "$QPID" "$TPID" "$SOCK" "$SOCK.ctrl"; kill "$tp" 2>/dev/null || true; wait "$tp" 2>/dev/null || true; }
 trap cleanup EXIT INT TERM; wait "$qp"; }
stop(){ running && kill "$(cat "$QPID")" || true; [[ -s "$TPID" ]] && kill "$(cat "$TPID")" 2>/dev/null || true; echo "Stop requested"; }
status(){ running && echo "QEMU running: $(cat "$QPID")" || echo "QEMU stopped"; [[ -s "$STATE/tpm2-00.permall" ]] && echo "TPM 2.0 state persistent" || echo "TPM not initialized"; [[ -s "$VARS" ]] && echo "OVMF VARS persistent" || echo "OVMF VARS absent"; }
reset_tpm(){ stopped; echo "This destroys the TPM identity and TPM-resident objects."; read -r -p "Type RESET-TPM: " x; [[ "$x" == RESET-TPM ]] || die "cancelled"; rm -rf "$STATE"; mkdir -m 0700 -p "$STATE"; swtpm_setup --tpm2 --tpmstate "$STATE"; chmod 0700 "$STATE"; }
case "${1:-help}" in prepare) prepare;; start) start;; stop) stop;; status) status;; reset-tpm) reset_tpm;; require-stopped) stopped;; *) echo "Usage: vmctl.sh {prepare|start|stop|status|reset-tpm|require-stopped}";; esac
