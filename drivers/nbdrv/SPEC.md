# nbdrv - Nebulon Driver Framework

## Overview
Base driver framework library (libnbdrv.a) providing WDF-style driver/device/request lifecycle for all `.nbdrv` file-type drivers.

## File Types
| Type | Extension | Description |
|------|-----------|-------------|
| nbm | `.nbm` | Nebulon Boot Module |
| nbt | `.nbt` | Nebulon Boot Table |
| ncfg | `.ncfg` | Nebulon Configuration |
| nvtx | `.nvtx` | Nebulon Telemetry Log |
| nbdrv | `.nbdrv` | Nebulon Driver |

## Architecture
```
NB_DRIVER_OBJECT
 └─ NB_DEVICE_OBJECT[]
     ├─ NB_REQUEST_QUEUE[] (IRP dispatch)
     ├─ NB_INTERRUPT
     ├─ NB_DMA_ENGINE
     └─ Power state
```

## Key APIs
- `nb_driver_create/destroy` - Driver lifecycle
- `nb_device_create/destroy` - Device lifecycle
- `nb_queue_create/insert/remove` - Request queuing
- `nb_request_create/complete/cancel` - Request handling
- `nb_interrupt_create/connect/disconnect` - Interrupt management
- `nb_dma_create/setup/start/abort` - DMA engine
- `nb_lock_*` - Spinlock primitives
- `nb_ring_buffer_*` - Lock-free ring buffer
- `nb_crc32` - IEEE 802.3 CRC32

## Build
```
make          # Builds libnbdrv.a
make install  # Installs to ROOT/tools/
make test     # Builds and runs tests
```
