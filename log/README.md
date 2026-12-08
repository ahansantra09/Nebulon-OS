# Nebulon Event Trace (NVTX)

NVTX is Nebulon's structured event-log subsystem. It is an EVTX-inspired binary log format, not a claim of Windows Event Log feature parity.

## Runtime location

Boot log: `EFI/NEBULON/log/Boot.nvtx`

Rotated boot logs: `EFI/NEBULON/log/archive/Boot_<timestamp>.nvtx`

The active file keeps the `.nvtx` extension. Build outputs are generated under `log/build/` and are not committed.

## Layout

- `include/`: public logger API and packed on-disk format definitions
- `src/`: logger, writer, reader, recovery, rotation and statistics
- `tools/`: host-side dump, build, extraction and registry utilities
- `tests/`: C17 regression and fault-injection tests
- `spec/`: normative format and security specifications
- `event-codes.csv`: stable event-code registry

## Build and test

```sh
make -C log list
make -C log clean
make -C log test
make -C log all
```

The test suite covers record sizing, reopen, abrupt shutdown recovery, a torn file-header commit, multi-chunk traversal, chunk tampering, header tampering, reset, rotation, backup rotation and fail-closed compaction.

## Guarantees and limits

CRC32 detects accidental corruption; it is not a cryptographic authenticity mechanism. See [NVTX Security](spec/NVTX-SECURITY.md) for the current threat model and the remaining work required before claiming Windows-equivalent protection.
