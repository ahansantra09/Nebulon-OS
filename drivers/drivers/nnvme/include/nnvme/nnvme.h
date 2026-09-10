#ifndef NNVME_H
#define NNVME_H
#include "nbdrv.h"

#define NNVME_MAX_DEVICES 16
#define NNVME_MAX_NAMESPACES 16
#define NNVME_MAX_QUEUE_DEPTH 256
#define NNVME_PAGE_SIZE 4096

#define NNVME_ADMIN_QUEUE_DEPTH 32
#define NNVME_IO_QUEUE_DEPTH 256

#define NNVME_IOCTL_QUERY        0x81020000
#define NNVME_IOCTL_START        0x81020004
#define NNVME_IOCTL_STOP         0x81020008
#define NNVME_IOCTL_IDENTIFY     0x8102000C
#define NNVME_IOCTL_READ         0x81020010
#define NNVME_IOCTL_WRITE        0x81020014
#define NNVME_IOCTL_FLUSH        0x81020018
#define NNVME_IOCTL_GET_NS_INFO  0x8102001C
#define NNVME_IOCTL_GET_CTRL_INFO 0x81020020

#pragma pack(push, 1)

typedef struct {
    uint64_t cap;
    uint32_t vs;
    uint32_t intms;
    uint32_t intmc;
    uint32_t cc;
    uint32_t rsvd1;
    uint32_t csts;
    uint32_t nssr;
    uint32_t aqa;
    uint64_t asq;
    uint64_t acq;
} NNVME_REGISTERS;

typedef struct {
    uint8_t  opcode;
    uint8_t  flags;
    uint16_t cid;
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
} NNVME_SUBMISSION_QUEUE_ENTRY;

typedef struct {
    uint32_t command_specific;
    uint32_t rsvd;
    uint16_t sq_head_pointer;
    uint16_t sq_identifier;
    uint16_t command_identifier;
    uint16_t phase_tag;
} NNVME_COMPLETION_QUEUE_ENTRY;

typedef struct {
    uint16_t vendor_id;
    uint16_t subsystem_vendor_id;
    char     serial_number[20];
    char     model_number[40];
    char     firmware_revision[8];
    uint8_t  recommended_arb_st;
    uint8_t  arbitration;
    uint16_t oacs;
    uint8_t  acl;
    uint8_t  aerl;
    uint8_t  frmw;
    uint8_t  lpa;
    uint8_t  elpe;
    uint8_t  npss;
    uint8_t  avscc;
    uint8_t  apsta;
    uint16_t wctemp;
    uint16_t cctemp;
    uint8_t  rsvd234[242];
    uint8_t  sqes;
    uint8_t  cqes;
    uint16_t maxcmd;
    uint32_t nn;
    uint8_t  rsvd280[3];
    uint8_t  fna;
    uint8_t  vwc;
    uint16_t awun;
    uint16_t awupf;
    uint8_t  nvscc;
    uint8_t  rsvd293;
    uint16_t acwu;
    uint16_t rsvd296;
    uint32_t sgls;
    uint8_t  rsvd304[224];
} NNVME_IDENTIFY_CONTROLLER;

typedef struct {
    uint64_t nsze;
    uint64_t ncap;
    uint64_t nuse;
    uint8_t  nsfeat;
    uint8_t  nlbaf;
    uint8_t  flbas;
    uint8_t  mc;
    uint8_t  dpc;
    uint8_t  dps;
    uint8_t  nmic;
    uint8_t  rescap;
    uint8_t  fpi;
    uint8_t  rsvd32[94];
    uint8_t  vs[128];
} NNVME_IDENTIFY_NAMESPACE;

typedef struct {
    uint32_t block_size;
    uint32_t total_blocks;
    uint64_t capacity_bytes;
    uint32_t namespace_id;
    uint8_t  active;
    uint8_t  rsvd[3];
} NNVME_NS_INFO;

typedef struct {
    uint64_t cap;
    uint32_t vs;
    uint32_t cc;
    uint32_t csts;
    uint32_t nn;
    char     serial[20];
    char     model[40];
    char     firmware[8];
} NNVME_CTRL_INFO;

typedef struct {
    uint64_t lba;
    uint32_t count;
    uint32_t nsid;
    void    *buffer;
} NNVME_IO_INPUT;

#pragma pack(pop)

typedef struct _NNVME_QUEUE {
    void                        *submission_virt;
    uint64_t                     submission_phys;
    void                        *completion_virt;
    uint64_t                     completion_phys;
    uint32_t                     depth;
    uint32_t                     head;
    uint32_t                     tail;
    uint16_t                     phase;
    uint16_t                     queue_id;
    volatile uint32_t           *doorbell;
} NNVME_QUEUE;

typedef struct _NNVME_NAMESPACE {
    NNVME_IDENTIFY_NAMESPACE     identify;
    NNVME_NS_INFO                info;
    uint32_t                     namespace_id;
    int                          active;
} NNVME_NAMESPACE;

typedef struct _NNVME_DEVICE_EXT {
    NB_KERNEL_IFACE             *kernel;
    NB_DEVICE_OBJECT            *device;
    NB_LOCK                      lock;
    int                          initialized;
    int                          running;
    NNVME_REGISTERS             *regs;
    void                        *regs_virt;
    uint64_t                     regs_phys;
    uint32_t                     regs_size;
    NNVME_QUEUE                  admin_sq;
    NNVME_QUEUE                  admin_cq;
    NNVME_QUEUE                  io_sq;
    NNVME_QUEUE                  io_cq;
    NNVME_NAMESPACE              namespaces[NNVME_MAX_NAMESPACES];
    uint32_t                     namespace_count;
    NNVME_IDENTIFY_CONTROLLER    controller_id;
    uint32_t                     total_commands;
    uint32_t                     completed_commands;
    uint32_t                     failed_commands;
    uint16_t                     next_command_id;
} NNVME_DEVICE_EXT;

#endif
