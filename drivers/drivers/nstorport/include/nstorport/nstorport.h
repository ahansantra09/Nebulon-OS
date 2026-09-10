#ifndef NSTORPORT_H
#define NSTORPORT_H
#include "nbdrv.h"

#define NSTORPORT_MAX_PORTS    32
#define NSTORPORT_MAX_LUNS     32
#define NSTORPORT_MAX_CHANNELS 4
#define NSTORPORT_TAG_SIGNATURE 0x53544F52

#define NSTORPORT_IOCTL_QUERY          0x81080000
#define NSTORPORT_IOCTL_START          0x81080004
#define NSTORPORT_IOCTL_STOP           0x81080008
#define NSTORPORT_IOCTL_SCAN_BUS       0x8108000C
#define NSTORPORT_IOCTL_GET_PORT_INFO  0x81080010
#define NSTORPORT_IOCTL_GET_LUN_INFO   0x81080014
#define NSTORPORT_IOCTL_ISSUE_SRB      0x81080018
#define NSTORPORT_IOCTL_RESET_BUS      0x8108001C
#define NSTORPORT_IOCTL_EXECUTE_PASS    0x81080020

#pragma pack(push, 1)

typedef enum _NSTORPORT_SRB_STATUS {
    NSTORPORT_SRB_SUCCESS = 0,
    NSTORPORT_SRB_ERROR,
    NSTORPORT_SRB_BUSY,
    NSTORPORT_SRB_INVALID_REQUEST,
    NSTORPORT_SRB_SELECTION_TIMEOUT,
    NSTORPORT_SRB_DATA_OVERRUN,
    NSTORPORT_SRB_DATA_UNDERRUN,
    NSTORPORT_SRB_COMMAND_TIMEOUT,
    NSTORPORT_SRB_RESET,
    NSTORPORT_SRB_ABORTED
} NSTORPORT_SRB_STATUS;

typedef enum _NSTORPORT_SRB_FUNCTION {
    NSTORPORT_SRB_EXECUTE_SCSI = 0,
    NSTORPORT_SRB_IO_CONTROL,
    NSTORPORT_SRB_OPEN,
    NSTORPORT_SRB_CLOSE,
    NSTORPORT_SRB_SHUTDOWN,
    NSTORPORT_SRB_FLUSH
} NSTORPORT_SRB_FUNCTION;

typedef enum _NSTORPORT_PORT_TYPE {
    NSTORPORT_PORT_TYPE_UNKNOWN = 0,
    NSTORPORT_PORT_TYPE_SATA,
    NSTORPORT_PORT_TYPE_SAS,
    NSTORPORT_PORT_TYPE_USB,
    NSTORPORT_PORT_TYPE_NVME,
    NSTORPORT_PORT_TYPE_VIRTIO,
    NSTORPORT_PORT_TYPE_RAMDISK
} NSTORPORT_PORT_TYPE;

typedef struct _NSTORPORT_PORT_INFO {
    uint32_t               port_number;
    NSTORPORT_PORT_TYPE    port_type;
    uint32_t               max_lun_count;
    uint32_t               active_lun_count;
    uint32_t               queue_depth;
    uint32_t               max_transfer_size;
    uint32_t               max_sg_count;
    uint32_t               sector_size;
    uint64_t               total_capacity;
    char                   vendor_id[8];
    char                   product_id[16];
    char                   revision[4];
    char                   serial_number[20];
    int                    port_active;
    uint32_t               port_flags;
} NSTORPORT_PORT_INFO;

typedef struct _NSTORPORT_LUN_INFO {
    uint32_t               port_number;
    uint32_t               path_id;
    uint32_t               target_id;
    uint32_t               lun;
    uint32_t               sector_size;
    uint64_t               max_lba;
    uint64_t               capacity;
    uint32_t               device_type;
    int                    removable;
    int                    write_protect;
    char                   vendor_id[8];
    char                   product_id[16];
    char                   revision[4];
    char                   serial_number[20];
} NSTORPORT_LUN_INFO;

typedef struct _NSTORPORT_SRB {
    uint32_t                 tag;
    NSTORPORT_SRB_FUNCTION   function;
    NSTORPORT_SRB_STATUS     status;
    uint32_t                 path_id;
    uint32_t                 target_id;
    uint32_t                 lun;
    uint8_t                  cdb[16];
    uint8_t                  cdb_length;
    void                    *data_buffer;
    uint32_t                 data_transfer_length;
    uint32_t                 bytes_transferred;
    uint32_t                 timeout_seconds;
    uint32_t                 flags;
    uint8_t                  sense_data[18];
    uint32_t                 sense_length;
    void                    *context;
} NSTORPORT_SRB;

typedef struct _NSTORPORT_BUS_SCAN_RESULT {
    uint32_t               port_count;
    NSTORPORT_PORT_INFO    ports[NSTORPORT_MAX_PORTS];
    uint32_t               lun_count;
    NSTORPORT_LUN_INFO     luns[NSTORPORT_MAX_LUNS];
} NSTORPORT_BUS_SCAN_RESULT;

#pragma pack(pop)

typedef struct _NSTORPORT_MINIPORT {
    NB_DEVICE_OBJECT      *device;
    NB_DISPATCH_TABLE     *dispatch;
    NSTORPORT_PORT_TYPE    port_type;
    int                    active;
} NSTORPORT_MINIPORT;

typedef struct _NSTORPORT_DEVICE_EXT {
    NB_KERNEL_IFACE       *kernel;
    NB_DEVICE_OBJECT      *device;
    NB_LOCK                lock;
    int                    initialized;
    int                    bus_scanned;
    NSTORPORT_PORT_INFO    ports[NSTORPORT_MAX_PORTS];
    uint32_t               port_count;
    NSTORPORT_LUN_INFO     luns[NSTORPORT_MAX_LUNS];
    uint32_t               lun_count;
    NSTORPORT_MINIPORT     miniports[NSTORPORT_MAX_PORTS];
    uint32_t               miniport_count;
    uint32_t               next_tag;
    uint32_t               srb_completed;
    uint32_t               srb_failed;
} NSTORPORT_DEVICE_EXT;

#endif
