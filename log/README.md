# Nebulon Event Trace (NVTX)

NVTX is Nebulon's structured event-log subsystem. Its native .nvtx storage format is independent of Microsoft's binary .evtx format. The host dumper exports Windows Event schema XML (Events / Event / System / EventData) for inspection and data interchange; this does not make .nvtx files native .evtx files.

## Runtime location

Boot log: `EFI/NEBULON/log/Boot.nvtx`

Rotated boot logs: `EFI/NEBULON/log/archive/Boot_<timestamp>.nvtx`

The active file keeps the `.nvtx` extension. Build outputs are generated under `log/build/` and are not committed.

## Layout

- `include/`: public logger API, packed on-disk format, event-service and built-in provider catalog interfaces
- `src/`: native logger, writer, reader, recovery, rotation, provider/channel event service and built-in event catalog
- `tools/`: host-side dump, build, extraction and registry utilities
- `tests/`: C17 regression and fault-injection tests
- `spec/`: normative format, security, event-service and Windows Event interoperability specifications
- `event-codes.csv`: stable event-code registry

## Build and test

```sh
make -C log list
make -C log clean
make -C log test
make -C log all
```

The test suite covers record sizing, reopen, abrupt shutdown recovery, a torn file-header commit, multi-chunk traversal, chunk tampering, header tampering, reset, rotation, backup rotation and fail-closed compaction. nvtxdump emits Windows Event schema XML by default (-x); use -L for the legacy text view and -j for JSON.

## Event service

`nvtx_service.h` defines the OS event-service layer. It provides provider GUIDs and event manifests, named authenticated channels, principal-based authorization, trusted process identity resolution, bounded priority-aware ingestion, optional authenticated durable provider/event/channel-policy catalog snapshots (catalog v2) and durable queue snapshots with at-least-once restart replay, typed message-template insertion values, synchronous persistence for critical/audit and configured synchronous channels, authenticated cursor/query revalidation, log-bound resumable query bookmarks, typed message templates, strict query filters, integrity-specific errors, provider/channel/event enumeration, channel statistics, ordered flush-and-archive clearing, authorized shutdown, runtime channel policy updates, bounded retention/rotation, bounded asynchronous subscriber delivery queue and worker dispatch, local export and resumable forwarding hooks. `nvtx_builtin.h` exposes the built-in catalog aligned with `event-codes.csv`, with stable provider-local EventID assignments in `nvtx_builtin.c`. See [NVTX Event Service](spec/NVTX-SERVICE.md) for initialization order, callback contracts, security boundaries and remaining production work.

The service borrows logger handles; the OS must keep them alive and route all access through the service synchronization callbacks. The queue can use a platform-provided durable snapshot backend with at-least-once replay; it is not yet an append-only WAL or exactly-once queue. Forwarding callbacks are not a built-in network transport.

## Guarantees and limits

CRC32 detects accidental corruption; authenticated NVTX v5 logs additionally use HMAC-SHA-256 for keyed authenticity. See [NVTX Security](spec/NVTX-SECURITY.md), [NVTX Event Service](spec/NVTX-SERVICE.md) for runtime policy/durability boundaries, and [Windows Event interoperability](spec/NVTX-WINDOWS-EVENT-INTEROP.md) for the XML mapping and remaining work. XML interoperability is not native .evtx binary compatibility or Windows Event Log service parity.
