#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define AHCI_CAP        0x00
#define AHCI_GHC        0x04
#define AHCI_IS         0x08
#define AHCI_PI         0x0C
#define AHCI_CMD        0x18
#define AHCI_SERR       0x30
#define AHCI_CAP2       0x24
#define AHCI_BOHC       0x28

#define AHCI_PORT_CMD       0x18
#define AHCI_PORT_TFD       0x20
#define AHCI_PORT_SIG       0x24
#define AHCI_PORT_SSTS      0x28
#define AHCI_PORT_SCTL      0x2C
#define AHCI_PORT_SERR      0x30
#define AHCI_PORT_IS        0x38
#define AHCI_PORT_IE        0x3C
#define AHCI_PORT_CMD_ADDR  0x00
#define AHCI_PORT_CMD_ADDRU 0x04
#define AHCI_PORT_FBS_ADDR  0x08
#define AHCI_PORT_FBS_ADDRU 0x0C

#define AHCI_GHC_HR         (1u << 0)
#define AHCI_GHC_IE         (1u << 1)
#define AHCI_GHC_AE         (1u << 31)

#define AHCI_PORT_CMD_ST    (1u << 0)
#define AHCI_PORT_CMD_FRE   (1u << 4)
#define AHCI_PORT_CMD_FR    (1u << 14)
#define AHCI_PORT_CMD_CR    (1u << 15)

#define AHCI_PORT_TFD_BSY   0x80
#define AHCI_PORT_TFD_DRQ   0x08
#define AHCI_PORT_TFD_ERR   0x01

#define AHCI_PORT_SSTS_DET_MASK   0x0F
#define AHCI_PORT_SSTS_DET_PRESENT 0x01

#define AHCI_CMD_READ_DMA_EXT    0x25
#define AHCI_CMD_WRITE_DMA_EXT   0x35
#define AHCI_CMD_IDENTIFY_DEVICE 0xEC
#define AHCI_FIS_TYPE_H2D        0x27

#define AHCI_MAX_PORTS      32
#define AHCI_MAX_CMD_SLOTS  32
#define AHCI_CMD_LIST_SIZE  1024
#define AHCI_FIS_SIZE       256
#define AHCI_CMD_TABLE_SIZE 1024

#define AHCI_IOCTL_GET_PORT_COUNT    0x200
#define AHCI_IOCTL_GET_PORT_INFO     0x201
#define AHCI_IOCTL_GET_TOTAL_SECTORS 0x202
#define AHCI_IOCTL_GET_SECTOR_SIZE   0x203

typedef struct __attribute__((packed)) {
    uint8_t cfl;
    uint8_t a;
    uint16_t prdtl;
    uint32_t prdbc;
    uint64_t ctba;
    uint32_t reserved;
} AHCI_CMD_HEADER;

typedef struct __attribute__((packed)) {
    uint8_t fis_type;
    uint8_t pmport_crio;
    uint8_t command;
    uint8_t features_lo;
    uint8_t lba_low;
    uint8_t lba_mid;
    uint8_t lba_high;
    uint8_t device;
    uint8_t lba_ext_lo;
    uint8_t lba_ext_mid;
    uint8_t lba_ext_high;
    uint8_t features_hi;
    uint16_t count;
    uint8_t icc;
    uint8_t control;
    uint8_t reserved[4];
} AHCI_H2D_FIS;

typedef struct __attribute__((packed)) {
    uint32_t base_addr_lo;
    uint32_t base_addr_hi;
    uint32_t reserved;
    uint32_t byte_count;
} AHCI_PRDT_ENTRY;

typedef struct __attribute__((packed)) {
    AHCI_H2D_FIS cfis;
    uint8_t padding[44];
    AHCI_PRDT_ENTRY prdt[1];
} AHCI_COMMAND_TABLE;

typedef struct {
    volatile uint32_t *abar;
    uint32_t port_count;
    uint32_t ports_implemented;
    void *cmd_list_virt[AHCI_MAX_PORTS];
    uint32_t cmd_list_phys[AHCI_MAX_PORTS];
    void *fis_virt[AHCI_MAX_PORTS];
    uint32_t fis_phys[AHCI_MAX_PORTS];
    void *cmd_table_virt[AHCI_MAX_PORTS];
    uint32_t cmd_table_phys[AHCI_MAX_PORTS];
} AHCI_CONTROLLER;

typedef struct {
    AHCI_CONTROLLER *controller;
    uint32_t port;
    uint64_t total_sectors;
    uint32_t sector_size;
    NB_LOCK lock;
} AHCI_PORT_DATA;

void nahci_init(NB_KERNEL_IFACE *kernel);
