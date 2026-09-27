#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define NVMe_REG_CAP       0x00
#define NVMe_REG_VS        0x08
#define NVMe_REG_INTMS      0x0C
#define NVMe_REG_INTMC      0x10
#define NVMe_REG_CC         0x14
#define NVMe_REG_CSTS       0x1C
#define NVMe_REG_AQA        0x24
#define NVMe_REG_ASQ        0x28
#define NVMe_REG_ACQ        0x30

#define NVMe_CMD_IDENTIFY       0x06
#define NVMe_CMD_CREATE_IO_CQ   0x05
#define NVMe_CMD_CREATE_IO_SQ   0x01
#define NVMe_CMD_DELETE_IO_CQ   0x04
#define NVMe_CMD_DELETE_IO_SQ   0x00

#define NVMe_CMD_READ           0x02
#define NVMe_CMD_WRITE          0x01
#define NVMe_CMD_FLUSH          0x00

#define NVMe_CC_EN              (1 << 0)
#define NVMe_CC_CSS_NVM         (0 << 4)
#define NVMe_CC_MPS_SHFT        12
#define NVMe_CC_AMBS_SHFT       11
#define NVMe_CC_IOQES_SHFT      16
#define NVMe_CC_ADMINQES_SHFT   20

#define NVMe_CSTS_RDY           (1 << 0)
#define NVMe_CSTS_CFS           (1 << 1)

#define NVMe_AQA_AQS_MASK       0xFFF
#define NVMe_AQA_ACQSIZE_MASK   (0xFFF << 16)

#define NVMe_IDENTIFY_CNS_NS    0x00
#define NVMe_IDENTIFY_CNS_CTRL  0x01

#define NVMe_PRP_PAGE_SIZE      4096

#define NVMe_IO_QUEUE_SIZE      256
#define NVMe_ADMIN_QUEUE_SIZE   32

typedef struct __attribute__((packed)) {
    uint32_t cdw0;
    uint32_t nsid;
    uint64_t rsvd2;
    uint64_t mptr;
    uint64_t prp1;
    uint64_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
} NVMe_SUBMISSION_QUEUE_ENTRY;

typedef struct __attribute__((packed)) {
    uint32_t dword0;
    uint32_t rsvd2;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t cid;
    uint16_t status;
} NVMe_COMPLETION_QUEUE_ENTRY;

typedef struct {
    volatile uint32_t *regs;
    uint32_t doorbell_stride;
    uint32_t max_queue_entries;

    NVMe_SUBMISSION_QUEUE_ENTRY *admin_sq;
    NVMe_COMPLETION_QUEUE_ENTRY *admin_cq;
    uint32_t admin_sq_phys, admin_cq_phys;
    uint16_t admin_sq_head, admin_cq_tail;
    uint8_t admin_phase;

    NVMe_SUBMISSION_QUEUE_ENTRY *io_sq;
    NVMe_COMPLETION_QUEUE_ENTRY *io_cq;
    uint32_t io_sq_phys, io_cq_phys;
    uint16_t io_sq_head, io_cq_tail;
    uint8_t io_phase;
    uint32_t queue_size;

    uint64_t total_sectors;
    uint32_t sector_size;
    NB_LOCK lock;
    uint16_t next_cid;
} NVMe_CONTROLLER;

void nnvme_init(NB_KERNEL_IFACE *kernel);
