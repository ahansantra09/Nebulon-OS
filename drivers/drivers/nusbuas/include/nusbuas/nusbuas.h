#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define UAS_IU_COMMAND       0x01
#define UAS_IU_RESPONSE      0x21
#define UAS_IU_TASK_MGMT     0x02
#define UAS_IU_READY         0x16
#define UAS_IU_READY_TO_RX   0x17
#define UAS_IU_COMMAND_STATUS 0x21

#define UAS_CDB_READ10   0x28
#define UAS_CDB_WRITE10  0x2A
#define UAS_CDB_INQUIRY  0x12
#define UAS_CDB_READ_CAPACITY10  0x25

#define UAS_UFI_CMD_SIZE  31
#define UAS_UFI_RSP_SIZE  16

#define NUSBUAS_IOCTL_GET_TOTAL_SECTORS 0x300
#define NUSBUAS_IOCTL_GET_SECTOR_SIZE   0x301

typedef struct __attribute__((packed)) {
    uint8_t  iu_id;
    uint8_t  rsvd;
    uint8_t  lun;
    uint8_t  cdb_length;
    uint8_t  rsvd2[4];
    uint8_t  cdb[16];
} UAS_SCSI_COMMAND_IU;

typedef struct __attribute__((packed)) {
    uint8_t  iu_id;
    uint8_t  rsvd;
    uint16_t tag;
    uint8_t  status;
    uint8_t  rsvd2[3];
    uint32_t residual_count;
    uint8_t  sense[18];
} UAS_RESPONSE_IU;

typedef struct {
    NB_DEVICE_OBJECT *target;
    uint64_t total_sectors;
    uint32_t sector_size;
    uint8_t  lun;
    NB_LOCK  lock;
} NUSBUAS_DEVICE;

typedef struct {
    NUSBUAS_DEVICE *device_data;
    uint32_t total_sectors;
    uint32_t sector_size;
    NB_LOCK  lock;
} NUSBUAS_CHILD;

void nusbuas_init(NB_KERNEL_IFACE *kernel);
