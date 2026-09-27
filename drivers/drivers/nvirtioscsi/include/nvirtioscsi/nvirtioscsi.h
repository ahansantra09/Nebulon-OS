#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define VIRTIO_SCSI_REG_DEVICE_FEATURES  0x00
#define VIRTIO_SCSI_REG_DRIVER_FEATURES  0x04
#define VIRTIO_SCSI_REG_QUEUE_ADDR       0x08
#define VIRTIO_SCSI_REG_QUEUE_SIZE       0x0C
#define VIRTIO_SCSI_REG_QUEUE_SELECT     0x10
#define VIRTIO_SCSI_REG_QUEUE_NOTIFY     0x14
#define VIRTIO_SCSI_REG_STATUS           0x18

#define VIRTIO_SCSI_STATUS_ACKNOWLEDGE   0x01
#define VIRTIO_SCSI_STATUS_DRIVER        0x02
#define VIRTIO_SCSI_STATUS_DRIVER_OK     0x04
#define VIRTIO_SCSI_STATUS_FEATURES_OK   0x08
#define VIRTIO_SCSI_STATUS_FAILED        0x80

#define VIRTIO_SCSI_VQ_REQUESTS   0
#define VIRTIO_SCSI_VQ_CONTROL    2

#define VIRTIO_VRING_DESC_F_NEXT       1
#define VIRTIO_VRING_DESC_F_WRITE      2

#define VIRTIO_SCSI_QUEUE_SIZE 256

#define SCSI_CMD_INQUIRY              0x12
#define SCSI_CMD_READ_CAPACITY_10     0x25
#define SCSI_CMD_READ_10              0x28
#define SCSI_CMD_WRITE_10             0x2A
#define SCSI_CMD_START_STOP_UNIT      0x1B
#define SCSI_CMD_TEST_UNIT_READY      0x00

typedef struct __attribute__((packed)) {
    uint8_t lun[8];
    uint8_t tag[4];
    uint8_t task_attr;
    uint8_t prio;
    uint8_t crn;
    uint8_t cdb_length;
    uint8_t cdb[16];
} VIRTIO_SCSI_REQ_HEADER;

typedef struct __attribute__((packed)) {
    uint32_t residual;
    uint16_t status;
    uint8_t response;
    uint8_t sense_len;
    uint8_t sense[58];
} VIRTIO_SCSI_RESP_HEADER;

#define VIRTIO_SCSI_S_OK           0
#define VIRTIO_SCSI_S_UNDERRUN     1
#define VIRTIO_SCSI_S_OVERRUN      2
#define VIRTIO_SCSI_S_MISCOMPARE   3
#define VIRTIO_SCSI_S_BAD_TARGET   4
#define VIRTIO_SCSI_S_RESET        5
#define VIRTIO_SCSI_S_CANCELLED    6

typedef struct __attribute__((packed)) {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} SCSI_VRING_DESCRIPTOR;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[];
} SCSI_VRING_AVAILABLE;

typedef struct __attribute__((packed)) {
    uint32_t id;
    uint32_t len;
} SCSI_VRING_USED_ELEMENT;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    SCSI_VRING_USED_ELEMENT ring[];
} SCSI_VRING_USED;

typedef struct {
    volatile uint32_t *regs;
    uint32_t io_base;
    uint16_t queue_size;
    SCSI_VRING_DESCRIPTOR *desc;
    SCSI_VRING_AVAILABLE *avail;
    SCSI_VRING_USED *used;
    uint32_t desc_phys, avail_phys, used_phys;
    uint16_t free_head;
    uint16_t num_free;
    uint16_t last_used_idx;
    uint64_t total_sectors;
    uint32_t sector_size;
    uint32_t tag_counter;
    NB_LOCK lock;
} VIRTIO_SCSI_DEVICE;

void nvirtioscsi_init(NB_KERNEL_IFACE *kernel);
