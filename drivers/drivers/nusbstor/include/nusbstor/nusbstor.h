#pragma once

#include <nbdrv.h>
#include <stdint.h>

#define USBSTOR_CBW_SIGNATURE 0x43425355
#define USBSTOR_CSW_SIGNATURE 0x53425355

#define USBSTOR_SUBCLASS_SCSI 0x06
#define USBSTOR_PROTOCOL_BBB  0x50

#define USBSTOR_CSW_STATUS_PASSED      0x00
#define USBSTOR_CSW_STATUS_FAILED      0x01
#define USBSTOR_CSW_STATUS_PHASE_ERROR 0x02

typedef struct __attribute__((packed)) {
    uint32_t dCBWSignature;
    uint32_t dCBWTag;
    uint32_t dCBWDataTransferLength;
    uint8_t  bmCBWFlags;
    uint8_t  bCBWLUN;
    uint8_t  bCBWCBLength;
    uint8_t  CBWCB[16];
} USBSTOR_CBW;

typedef struct __attribute__((packed)) {
    uint32_t dCSWSignature;
    uint32_t dCSWTag;
    uint32_t dCSWDataResidue;
    uint8_t  bCSWStatus;
} USBSTOR_CSW;

typedef struct {
    NB_DEVICE_OBJECT *device;
    uint64_t total_sectors;
    uint32_t sector_size;
    uint8_t lun;
    NB_LOCK lock;
    uint32_t tag_counter;
} USBSTOR_DEVICE;

#define USBSTOR_IOCTL_GET_DISK_INFO 0x200

void nusbstor_init(NB_KERNEL_IFACE *kernel);
