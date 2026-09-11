#ifndef NAHCI_H
#define NAHCI_H
#include "nbdrv.h"

#define NAHCI_MAX_PORTS 32
#define NAHCI_MAX_DEVICES 16
#define NAHCI_CMD_LIST_SIZE 32
#define NAHCI_FIS_SIZE 256

#define NAHCI_GHC     0x04
#define NAHCI_IS      0x08
#define NAHCI_PI      0x0C
#define NAHCI_VER     0x10
#define NAHCI_CCC_CTL 0x14
#define NAHCI_CCC_PORTS 0x18
#define NAHCI_EM_LOC  0x1C
#define NAHCI_EM_CTL  0x24
#define NAHCI_CAP2    0x24
#define NAHCI_CAP     0x00

#define NAHCI_GHC_HR     (1u << 0)
#define NAHCI_GHC_IE     (1u << 1)
#define NAHCI_GHC_AHCIEN (1u << 31)

#define NAHCI_PxCMD      0x18
#define NAHCI_PxSCTL     0x2C
#define NAHCI_PxSERR     0x30
#define NAHCI_PxSSTS     0x28
#define NAHCI_PxCI       0x38
#define NAHCI_PxSNTF     0x3C
#define NAHCI_PxIS       0x10
#define NAHCI_PxIE       0x14
#define NAHCI_PxTFD      0x20
#define NAHCI_PxSIG      0x24
#define NAHCI_PxACTIVATE 0x44
#define NAHCI_PxDEVSLP   0x44

#define NAHCI_PxCMD_ST    (1u << 0)
#define NAHCI_PxCMD_FRE   (1u << 4)
#define NAHCI_PxCMD_FR    (1u << 14)
#define NAHCI_PxCMD_CR    (1u << 15)

#define NAHCI_PxSSTS_DET_MASK 0x0F
#define NAHCI_PxSSTS_DET_PRESENT 0x01
#define NAHCI_PxSSTS_SPD_MASK   0xF0
#define NAHCI_PxSSTS_IPM_MASK   0xF00

#define NAHCI_CMD_READ_DMA_EXT  0x25
#define NAHCI_CMD_WRITE_DMA_EXT 0x35
#define NAHCI_CMD_CACHE_FLUSH   0xEA
#define NAHCI_CMD_IDENTIFY      0xEC
#define NAHCI_CMD_PACKET        0xA0

#define NAHCI_FIS_TYPE_REG_H2D  0x27
#define NAHCI_FIS_TYPE_REG_D2H  0x34
#define NAHCI_FIS_TYPE_DMA_ACT  0x39
#define NAHCI_FIS_TYPE_DMA_SETUP 0x41
#define NAHCI_FIS_TYPE_PIO_SETUP 0x5F
#define NAHCI_FIS_TYPE_DATA     0x46

#define NAHCI_IOCTL_QUERY        0x81010000
#define NAHCI_IOCTL_START        0x81010004
#define NAHCI_IOCTL_STOP         0x81010008
#define NAHCI_IOCTL_IDENTIFY     0x8101000C
#define NAHCI_IOCTL_READ         0x81010010
#define NAHCI_IOCTL_WRITE        0x81010014
#define NAHCI_IOCTL_FLUSH        0x81010018
#define NAHCI_IOCTL_GET_PORT_INFO 0x8101001C

#pragma pack(push, 1)

typedef struct {
    uint8_t  fis_type;
    uint8_t  pmrd_c;
    uint8_t  command;
    uint8_t  feature_l;
    uint8_t  lba_low;
    uint8_t  lba_mid;
    uint8_t  lba_high;
    uint8_t  device;
    uint8_t  lba_low_exp;
    uint8_t  lba_mid_exp;
    uint8_t  lba_high_exp;
    uint8_t  feature_h;
    uint8_t  sector_count_l;
    uint8_t  sector_count_h;
    uint8_t  _rsvd;
    uint8_t  control;
    uint8_t  _rsvd2[4];
} NAHCI_FIS_REG_H2D;

typedef struct {
    uint8_t  fis_type;
    uint8_t  status;
    uint8_t  error;
    uint8_t  lba_low;
    uint8_t  lba_mid;
    uint8_t  lba_high;
    uint8_t  device;
    uint8_t  lba_low_exp;
    uint8_t  lba_mid_exp;
    uint8_t  lba_high_exp;
    uint8_t  _rsvd;
    uint8_t  sector_count_l;
    uint8_t  sector_count_h;
    uint8_t  _rsvd2[2];
    uint8_t  status_h;
} NAHCI_FIS_REG_D2H;

typedef struct {
    uint8_t  fis_type;
    uint8_t  _rsvd;
    uint8_t  status;
    uint8_t  error;
    uint32_t lba;
    uint16_t _rsvd2;
    uint16_t sector_count;
    uint32_t _rsvd3;
    uint8_t  e_status;
    uint8_t  transfer_count_l;
    uint8_t  transfer_count_h;
    uint8_t  _rsvd4;
} NAHCI_FIS_PIO_SETUP;

typedef struct {
    uint16_t flags;
    uint16_t _rsvd;
    uint32_t buffer_lo;
    uint32_t buffer_hi;
    uint32_t _rsvd2;
    uint32_t transfer_count;
    uint32_t _rsvd3;
} NAHCI_FIS_DMA_SETUP;

typedef struct {
    uint8_t  cfis[16];
    uint8_t  acmd[16];
    uint8_t  rsvd[48];
} NAHCI_CMD_TABLE;

typedef struct {
    uint32_t opts;
    uint32_t addr_lo;
    uint32_t addr_hi;
    uint32_t _rsvd;
} NAHCI_PRD;

typedef struct {
    uint32_t opts;
    uint32_t base_lo;
    uint32_t base_hi;
    uint32_t rsvd;
    uint32_t dbg_lo;
    uint32_t dbg_hi;
    uint32_t rsvd2;
    uint16_t pktlen;
    uint16_t _rsvd3;
} NAHCI_CMD_HEADER;

typedef struct {
    uint32_t cap;
    uint32_t ghc;
    uint32_t is;
    uint32_t pi;
    uint32_t vs;
    uint32_t ccc_ctl;
    uint32_t ccc_ports;
    uint32_t em_loc;
    uint32_t em_ctl;
    uint32_t cap2;
    uint32_t bohc;
    uint8_t  rsvd[0xA4 - 0x2C];
    uint8_t  nvs[0xFF - 0xA4 + 1];
    uint8_t  rsvd2[0x180 - 0x100];
    uint32_t port[32];
} NAHCI_HBA_MEM;

typedef struct {
    uint8_t  port_num;
    uint8_t  active;
    uint8_t  speed;
    uint16_t sector_size;
    uint64_t max_lba;
    char     serial[20];
    char     model[40];
    char     firmware[8];
} NAHCI_PORT_INFO;

typedef struct {
    uint64_t lba;
    uint32_t count;
    uint8_t  port;
    void    *buffer;
} NAHCI_IO_INPUT;

typedef struct {
    uint32_t capacity_sectors;
    uint32_t sector_size;
    uint32_t port_count;
    uint32_t ahci_version;
} NAHCI_CONTROLLER_INFO;

#pragma pack(pop)

typedef struct _NAHCI_PORT {
    volatile uint32_t *virt_addr;
    uint64_t            phys_addr;
    NAHCI_CMD_HEADER   *cmd_list;
    uint64_t            cmd_list_phys;
    NAHCI_CMD_TABLE    *cmd_tables[NAHCI_CMD_LIST_SIZE];
    uint64_t            cmd_tables_phys[NAHCI_CMD_LIST_SIZE];
    void               *fis_recv;
    uint64_t            fis_recv_phys;
    uint8_t             port_num;
    uint8_t             active;
    uint16_t            sector_size;
    uint64_t            max_lba;
    NAHCI_PORT_INFO     info;
} NAHCI_PORT;

typedef struct _NAHCI_DEVICE_EXT {
    NB_KERNEL_IFACE    *kernel;
    NB_DEVICE_OBJECT   *device;
    NB_LOCK             lock;
    int                 initialized;
    int                 running;
    NAHCI_HBA_MEM      *hba;
    void               *hba_virt;
    uint64_t            hba_phys;
    uint32_t            hba_size;
    NAHCI_PORT          ports[NAHCI_MAX_PORTS];
    uint32_t            port_count;
    uint32_t            cap;
    uint32_t            version;
    uint32_t            commands_sent;
    uint32_t            commands_completed;
    uint32_t            commands_failed;
    uint8_t             next_tag;
} NAHCI_DEVICE_EXT;

#endif
