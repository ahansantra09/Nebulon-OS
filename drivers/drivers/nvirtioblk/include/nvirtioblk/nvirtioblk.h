#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define VIRTIO_REG_DEVICE_FEATURES  0x00
#define VIRTIO_REG_DRIVER_FEATURES  0x04
#define VIRTIO_REG_QUEUE_ADDR       0x08
#define VIRTIO_REG_QUEUE_SIZE       0x0C
#define VIRTIO_REG_QUEUE_SELECT     0x10
#define VIRTIO_REG_QUEUE_NOTIFY     0x14
#define VIRTIO_REG_STATUS           0x18

#define VIRTIO_STATUS_ACKNOWLEDGE   0x01
#define VIRTIO_STATUS_DRIVER        0x02
#define VIRTIO_STATUS_DRIVER_OK     0x04
#define VIRTIO_STATUS_FEATURES_OK   0x08
#define VIRTIO_STATUS_FAILED        0x80

#define VIRTIO_BLK_F_BLK_SIZE       (1 << 6)
#define VIRTIO_BLK_F_GEOMETRY       (1 << 10)

#define VIRTIO_BLK_T_IN             0
#define VIRTIO_BLK_T_OUT            1
#define VIRTIO_BLK_T_FLUSH          4
#define VIRTIO_BLK_T_GET_GEOMETRY   5

#define VIRTIO_BLK_S_OK             0
#define VIRTIO_BLK_S_IOERR          1
#define VIRTIO_BLK_S_UNSUPP         2

#define VIRTIO_VRING_DESC_F_NEXT       1
#define VIRTIO_VRING_DESC_F_WRITE      2
#define VIRTIO_VRING_DESC_F_INDIRECT   4

#define VIRTIO_VRING_AVAIL_F_NO_INTERRUPT 1

#define VIRTIO_QUEUE_SIZE 256

typedef struct __attribute__((packed)) {
    uint32_t type;
    uint32_t reserved;
    uint64_t sector;
} VIRTIO_BLK_REQUEST_HEADER;

typedef struct __attribute__((packed)) {
    uint32_t status;
} VIRTIO_BLK_REQUEST_STATUS;

typedef struct __attribute__((packed)) {
    uint16_t cylinders;
    uint8_t heads;
    uint8_t sectors;
} VIRTIO_BLK_GEOMETRY;

typedef struct __attribute__((packed)) {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} VIRTIO_VRING_DESCRIPTOR;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[];
} VIRTIO_VRING_AVAILABLE;

typedef struct __attribute__((packed)) {
    uint32_t id;
    uint32_t len;
} VIRTIO_VRING_USED_ELEMENT;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    VIRTIO_VRING_USED_ELEMENT ring[];
} VIRTIO_VRING_USED;

typedef struct {
    volatile uint32_t *regs;
    uint32_t io_base;
    uint16_t queue_size;
    VIRTIO_VRING_DESCRIPTOR *desc;
    VIRTIO_VRING_AVAILABLE *avail;
    VIRTIO_VRING_USED *used;
    uint32_t desc_phys, avail_phys, used_phys;
    uint16_t free_head;
    uint16_t num_free;
    uint16_t last_used_idx;
    uint64_t total_sectors;
    uint32_t sector_size;
    NB_LOCK lock;
} VIRTIO_BLK_DEVICE;

void nvirtioblk_init(NB_KERNEL_IFACE *kernel);
