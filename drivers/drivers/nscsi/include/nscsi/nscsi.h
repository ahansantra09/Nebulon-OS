#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define SCSI_CMD_TEST_UNIT_READY              0x00
#define SCSI_CMD_REQUEST_SENSE                0x03
#define SCSI_CMD_INQUIRY                      0x12
#define SCSI_CMD_MODE_SENSE_6                 0x1A
#define SCSI_CMD_START_STOP_UNIT              0x1B
#define SCSI_CMD_PREVENT_ALLOW_MEDIUM_REMOVAL 0x1E
#define SCSI_CMD_READ_CAPACITY_10             0x25
#define SCSI_CMD_READ_10                      0x28
#define SCSI_CMD_WRITE_10                     0x2A
#define SCSI_CMD_READ_16                      0x88
#define SCSI_CMD_WRITE_16                     0x8A
#define SCSI_CMD_SERVICE_ACTION_IN_16         0x9E

#define SCSI_SENSE_NO_SENSE           0x00
#define SCSI_SENSE_RECOVERED_ERROR    0x01
#define SCSI_SENSE_NOT_READY          0x02
#define SCSI_SENSE_MEDIUM_ERROR       0x03
#define SCSI_SENSE_HARDWARE_ERROR     0x04
#define SCSI_SENSE_ILLEGAL_REQUEST    0x05

#define SCSI_CDB_6    6
#define SCSI_CDB_10   10
#define SCSI_CDB_16   16

typedef struct {
    NB_STATUS (*send_cdb)(void *controller_data, uint8_t *cdb, uint8_t cdb_len,
                          void *data_buf, uint32_t data_len, int is_write);
    void *controller_data;
    uint64_t total_sectors;
    uint32_t sector_size;
    uint8_t inquiry_data[96];
    NB_LOCK lock;
} SCSI_DEVICE;

typedef struct __attribute__((packed)) {
    uint8_t peripheral;
    uint8_t rmb;
    uint8_t version;
    uint8_t response_format;
    uint8_t additional_length;
    uint8_t padding[3];
    char vendor[8];
    char product[16];
    char revision[4];
} SCSI_INQUIRY_DATA;

typedef struct __attribute__((packed)) {
    uint32_t last_lba;
    uint32_t block_size;
} SCSI_READ_CAPACITY_10_DATA;

void nscsi_init(NB_KERNEL_IFACE *kernel);
