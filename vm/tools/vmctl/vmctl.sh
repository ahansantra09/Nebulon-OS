#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd)"
DISK="$ROOT/vm/Nebulon.img"; RUN="$ROOT/vm/runtime"
STATE="$ROOT/vm/tpm/state"; FW="$ROOT/vm/firmware"
VARS="$FW/OVMF_VARS.fd"; QPID="$RUN/qemu.pid"; TPID="$RUN/swtpm.pid"
SOCK="$RUN/swtpm.sock"
MONITOR="$RUN/qemu-monitor.sock"
QMP="$RUN/qemu-qmp.sock"
TPM_OWNED_BY_VM=0
TPM_PID_LOCAL=""
mkdir -p "$RUN" "$STATE" "$FW"
die(){ echo "vmctl: $*" >&2; exit 1; }
code(){ if [[ -n "${NEB_OVMF_CODE:-}" && -s "$NEB_OVMF_CODE" ]]; then echo "$NEB_OVMF_CODE"; return; fi
 for p in /usr/share/edk2/x64/OVMF_CODE.fd /usr/share/edk2/x64/OVMF_CODE.4m.fd /usr/share/OVMF/OVMF_CODE.fd /usr/share/OVMF/OVMF_CODE_4M.fd; do [[ -s "$p" ]] && { echo "$p"; return; }; done
 die "OVMF_CODE missing; set NEB_OVMF_CODE"; }
template(){ if [[ -n "${NEB_OVMF_VARS_TEMPLATE:-}" && -s "$NEB_OVMF_VARS_TEMPLATE" ]]; then echo "$NEB_OVMF_VARS_TEMPLATE"; return; fi
 for p in /usr/share/edk2/x64/OVMF_VARS.fd /usr/share/edk2/x64/OVMF_VARS.4m.fd /usr/share/OVMF/OVMF_VARS.fd /usr/share/OVMF/OVMF_VARS_4M.fd; do [[ -s "$p" ]] && { echo "$p"; return; }; done
 die "OVMF_VARS missing; set NEB_OVMF_VARS_TEMPLATE"; }
# kill -0 also succeeds for zombies. Treat a terminated child as stopped
# so a parent shell can reap it without vmctl waiting on it forever.
pid_alive(){
 local pid="${1:-}" stat state
 [[ "$pid" =~ ^[0-9]+$ ]] || return 1
 kill -0 "$pid" 2>/dev/null || return 1
 [[ -r "/proc/$pid/stat" ]] || return 1
 IFS= read -r stat < "/proc/$pid/stat" || return 1
 stat="${stat##*) }"
 state="${stat%% *}"
 [[ "$state" != "Z" && "$state" != "X" ]]
}
running(){ [[ -s "$QPID" ]] && pid_alive "$(cat "$QPID")"; }
stopped(){ if running; then die "QEMU is running; stop it before modifying disk state."; fi; return 0; }
prepare(){ command -v qemu-system-x86_64 >/dev/null || die "install QEMU";
 command -v swtpm_setup >/dev/null || die "install swtpm-tools";
 [[ -s "$VARS" ]] || install -m 0600 "$(template)" "$VARS"
 echo "OVMF: $(code)"; echo "Persistent VARS: $VARS"; echo "Persistent TPM state: $STATE"; }
start_tpm(){
 command -v swtpm >/dev/null || die "install swtpm"
 local qemu_mode="${NEB_TPM_QEMU_MODE:-0}"
 local ready_socket="$SOCK"
 if [[ "$qemu_mode" == "1" ]]; then ready_socket="$SOCK.ctrl"; fi
 if [[ -s "$TPID" ]] && kill -0 "$(cat "$TPID")" 2>/dev/null; then
  if [[ -S "$ready_socket" ]] &&
     { [[ "$qemu_mode" == "1" && ! -S "$SOCK" ]] || [[ "$qemu_mode" != "1" && -S "$SOCK" && -S "$SOCK.ctrl" ]]; }; then
   echo "Persistent swtpm already running in $([[ "$qemu_mode" == "1" ]] && echo QEMU || echo tools) mode: $(cat "$TPID")"
   return
  fi
  die "swtpm is already running in the other mode; stop it with make -C vm tpm-stop before switching"
 fi
 rm -f "$SOCK" "$SOCK.ctrl" "$TPID"
 if [[ ! -s "$STATE/tpm2-00.permall" ]]; then
  [[ -z "$(find "$STATE" -mindepth 1 -maxdepth 1 -print -quit)" ]] || die "TPM state is nonempty but uninitialized; inspect before reset"
  swtpm_setup --tpm2 --tpmstate "$STATE"; chmod 0700 "$STATE"
 fi
 if [[ "$qemu_mode" == "1" ]]; then
  # QEMU's TPM emulator connects to the control channel and passes its own
  # command socket with CMD_SET_DATAFD. Do not create a --server socket here.
  swtpm socket --tpmstate "dir=$STATE" --ctrl "type=unixio,path=$SOCK.ctrl" --tpm2 &
 else
  # Host TPM tools use the command socket. In state-restore mode leave
  # TPM_Init and TPM2_Startup(STATE) to the caller so the saved volatile
  # state is loaded before the TPM is started. Normal mode starts clear.
  local startup_type="${NEB_TPM_STARTUP:-clear}"
  if [[ "$startup_type" == "state" ]]; then
   swtpm socket --tpmstate "dir=$STATE" --server "type=unixio,path=$SOCK" --ctrl "type=unixio,path=$SOCK.ctrl" --tpm2 &
  elif [[ "$startup_type" == "clear" ]]; then
   swtpm socket --tpmstate "dir=$STATE" --server "type=unixio,path=$SOCK" --ctrl "type=unixio,path=$SOCK.ctrl" --tpm2 --flags not-need-init,startup-clear &
  else
   die "NEB_TPM_STARTUP must be 'state' or 'clear'"
  fi
 fi
 local tp=$!; echo "$tp" > "$TPID"
 for _ in $(seq 1 100); do
  if [[ -S "$ready_socket" ]] && kill -0 "$tp" 2>/dev/null; then
   echo "Persistent swtpm started in $([[ "$qemu_mode" == "1" ]] && echo QEMU || echo tools) mode: $tp"; return
  fi
  sleep .1
 done
 kill "$tp" 2>/dev/null || true
 die "swtpm socket did not start"
}
stop_tpm(){
 stopped
 if [[ -s "$TPID" ]]; then
  local tp; tp="$(cat "$TPID")"
  kill "$tp" 2>/dev/null || true
  for _ in $(seq 1 50); do kill -0 "$tp" 2>/dev/null || break; sleep .1; done
  kill -0 "$tp" 2>/dev/null && die "swtpm did not stop cleanly"
 fi
 rm -f "$TPID" "$SOCK" "$SOCK.ctrl"
 echo "Persistent swtpm stopped; TPM state preserved."
}
start(){ [[ -s "$DISK" ]] || die "run make -C vm image first"; stopped
 command -v qemu-system-x86_64 >/dev/null || die "install QEMU"; command -v swtpm >/dev/null || die "install swtpm"
 [[ -s "$VARS" ]] || install -m 0600 "$(template)" "$VARS"
 exec 9>"$RUN/vm.lock"; flock -n 9 || die "VM already controlled by another process"
 TPM_OWNED_BY_VM=0
 TPM_PID_LOCAL=""
 # QEMU's emulator backend requires the control-only swtpm mode. A host-tools
 # mode instance also has the command server socket and cannot accept
 # CMD_SET_DATAFD, so replace it before starting the VM.
 if [[ ! -S "$SOCK.ctrl" || -S "$SOCK" || ! -s "$TPID" ]] || ! kill -0 "$(cat "$TPID" 2>/dev/null || echo 0)" 2>/dev/null; then
  if [[ -s "$TPID" ]]; then stop_tpm; else rm -f "$SOCK" "$SOCK.ctrl"; fi
  NEB_TPM_QEMU_MODE=1 start_tpm
  TPM_PID_LOCAL="$(cat "$TPID")"; TPM_OWNED_BY_VM=1
 fi
 local serial_arg
 if [[ "${NEB_SERIAL_STDIO:-0}" == "1" ]]; then
  # Match the developer's known-good local invocation (-serial stdio).
  # The caller captures QEMU stdout/stderr, so firmware and guest COM1 output
  # are preserved in the surrounding boot log.
  serial_arg="stdio"
 elif [[ -n "${NEB_SERIAL_FILE:-}" ]]; then
  mkdir -p "$(dirname -- "$NEB_SERIAL_FILE")"
  : > "$NEB_SERIAL_FILE"
  serial_arg="file:$NEB_SERIAL_FILE"
 else
  serial_arg="tcp:127.0.0.1:${NEB_SERIAL_PORT:-4444},server=on,wait=off"
 fi
 rm -f "$MONITOR" "$QMP"
 # Optional EDID-backed capture modes. Normal local runs retain standard VGA.
 local -a video_args
 case "${NEB_QEMU_VIDEO_MODE:-}" in
  1080p) video_args=(-device VGA,edid=on,xres=1920,yres=1080) ;;
  1440p) video_args=(-device VGA,edid=on,xres=2560,yres=1440) ;;
  *) video_args=(-vga std) ;;
 esac
 # Use bootindex on the disk; do not combine it with legacy -boot order.
  # Prefer hardware virtualization when the host exposes KVM. TCG software
  # emulation distorts FPS measurements for SIMD-heavy NBA verification.
  local qemu_accel="${NEB_QEMU_ACCEL:-}"
  if [[ -z "$qemu_accel" ]]; then
   if [[ -c /dev/kvm && -r /dev/kvm && -w /dev/kvm ]]; then
    qemu_accel="kvm"
   else
    qemu_accel="tcg,thread=multi"
   fi
  fi
  echo "QEMU accelerator: $qemu_accel"
 qemu-system-x86_64 -name Nebulon-OS -machine q35,smm=on -global driver=cfi.pflash01,property=secure,value=on -accel "$qemu_accel" -cpu "${NEB_QEMU_CPU_MODEL:-max}" -smp "${NEB_QEMU_CPUS:-4}" -m "${NEB_QEMU_MEMORY:-4G}" \
  -drive "if=pflash,unit=0,format=raw,readonly=on,file=$(code)" -drive "if=pflash,unit=1,format=raw,file=$VARS" \
  -drive "if=none,id=nebdisk,format=raw,file=$DISK" -device ide-hd,drive=nebdisk,bus=ide.0,bootindex=1 \
  -chardev "socket,id=chrtpm,path=$SOCK.ctrl" -tpmdev emulator,id=tpm0,chardev=chrtpm -device tpm-crb,tpmdev=tpm0 \
  -serial "$serial_arg" -debugcon "file:${NEB_DEBUG_FILE:-/dev/null}" -global isa-debugcon.iobase=0xe9 -monitor "unix:$MONITOR,server=on,wait=off" -qmp "unix:$QMP,server=on,wait=off" \
  -d int,guest_errors,unimp -D "${NEB_QEMU_DEBUG_LOG:-/dev/null}" \
  "${video_args[@]}" -display "${NEB_QEMU_DISPLAY:-gtk}" -no-reboot &
 local qp=$!; echo "$qp" > "$QPID"; echo "QEMU PID $qp; serial $serial_arg"
 cleanup(){
  rm -f "$QPID" "$MONITOR" "$QMP"
  if [[ "$TPM_OWNED_BY_VM" -eq 1 ]]; then
   rm -f "$TPID" "$SOCK" "$SOCK.ctrl"
   kill "$TPM_PID_LOCAL" 2>/dev/null || true
   wait "$TPM_PID_LOCAL" 2>/dev/null || true
  fi
 }
 trap cleanup EXIT INT TERM; wait "$qp"; }
stop(){
 if running; then
  local pid
  pid="$(cat "$QPID")"
  if [[ "${NEB_QEMU_FORCE_STOP:-0}" == "1" ]]; then
   # Diagnostic TPM measurement pass: close QEMU's control-channel client
   # without issuing CMD_SHUTDOWN so the host can save swtpm volatile state.
   kill -KILL "$pid" 2>/dev/null || true
   # vmctl is a sibling of the process that owns QEMU; that parent must reap
   # the child. Do not wait for kill -0 to clear a zombie here.
   echo "QEMU force-stop requested; start process will reap PID $pid"
   return 0
  fi
  kill -TERM "$pid" 2>/dev/null || true
  for _ in {1..10}; do
   pid_alive "$pid" || return 0
   sleep 1
  done
  # A guest may ignore termination while halted in its kernel loop. The
  # caller owns the QEMU parent and will reap the child after this request.
  kill -KILL "$pid" 2>/dev/null || true
  echo "QEMU force-stop requested after graceful timeout; parent will reap PID $pid"
  return 0
 else
  echo "QEMU already stopped"
 fi
}
status(){ running && echo "QEMU running: $(cat "$QPID")" || echo "QEMU stopped"; [[ -s "$STATE/tpm2-00.permall" ]] && echo "TPM 2.0 state persistent" || echo "TPM not initialized"; [[ -s "$VARS" ]] && echo "OVMF VARS persistent" || echo "OVMF VARS absent"; }
reset_tpm(){ stopped; echo "This destroys the TPM identity and TPM-resident objects."; read -r -p "Type RESET-TPM: " x; [[ "$x" == RESET-TPM ]] || die "cancelled"; rm -rf "$STATE"; mkdir -m 0700 -p "$STATE"; swtpm_setup --tpm2 --tpmstate "$STATE"; chmod 0700 "$STATE"; }
case "${1:-help}" in prepare) prepare;; tpm-start) start_tpm;; tpm-stop) stop_tpm;; start) start;; stop) stop;; status) status;; reset-tpm) reset_tpm;; require-stopped) stopped;; *) echo "Usage: vmctl.sh {prepare|tpm-start|tpm-stop|start|stop|status|reset-tpm|require-stopped}";; esac
