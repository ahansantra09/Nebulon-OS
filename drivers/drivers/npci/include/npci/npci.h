#ifndef NPCI_H
#define NPCI_H
#include "nbdrv.h"
#define NPCI_MAX_DEVICES 64
#define NPCI_DRIVER_NAME "npci"
#define NPCI_VERSION_MAJOR 1
#define NPCI_VERSION_MINOR 0
#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC
#define PCI_VENDOR_ID     0x00
#define PCI_DEVICE_ID     0x02
#define PCI_COMMAND       0x04
#define PCI_STATUS        0x06
#define PCI_REVISION_ID   0x08
#define PCI_PROG_IF       0x09
#define PCI_SUBCLASS      0x0A
#define PCI_CLASS_CODE    0x0B
#define PCI_HEADER_TYPE   0x0E
#define PCI_BAR0          0x10
#define PCI_BAR1          0x14
#define PCI_BAR2          0x18
#define PCI_BAR3          0x1C
#define PCI_BAR4          0x20
#define PCI_BAR5          0x24
#define PCI_INTERRUPT_LINE 0x3C
#define PCI_INTERRUPT_PIN  0x3D
#define PCI_CAPABILITY_PTR 0x34
#define PCI_SUBSYSTEM_VENDOR 0x2C
#define PCI_SUBSYSTEM_ID     0x2E
#define NPCI_IOCTL_ENUMERATE       0x81000000
#define NPCI_IOCTL_FIND_DEVICE     0x81000004
#define NPCI_IOCTL_FIND_CLASS      0x81000008
#define NPCI_IOCTL_CONFIG_READ     0x8100000C
#define NPCI_IOCTL_CONFIG_WRITE    0x81000010
#define NPCI_IOCTL_GET_BAR         0x81000014
#define NPCI_IOCTL_GET_DEVICE_COUNT 0x81000018
typedef struct {
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t  class_code;
    uint8_t  subclass;
    uint8_t  prog_if;
    uint8_t  revision;
    uint32_t bar[6];
    uint32_t bar_size[6];
    uint8_t  interrupt_line;
    uint8_t  interrupt_pin;
    uint8_t  bus;
    uint8_t  dev;
    uint8_t  func;
    uint16_t subsystem_vendor;
    uint16_t subsystem_id;
} NPCI_DEVICE_INFO;
typedef struct {
    uint16_t vendor_id;
    uint16_t device_id;
} NPCI_FIND_INPUT;
typedef struct {
    uint8_t class_code;
    uint8_t subclass;
} NPCI_FIND_CLASS_INPUT;
typedef struct {
    uint8_t bus;
    uint8_t dev;
    uint8_t func;
    uint8_t offset;
} NPCI_CONFIG_READ_INPUT;
typedef struct {
    uint8_t  bus;
    uint8_t  dev;
    uint8_t  func;
    uint8_t  offset;
    uint32_t value;
} NPCI_CONFIG_WRITE_INPUT;
typedef struct {
    uint8_t bus;
    uint8_t dev;
    uint8_t func;
    uint8_t bar_index;
} NPCI_GET_BAR_INPUT;
typedef struct {
    NPCI_DEVICE_INFO devices[NPCI_MAX_DEVICES];
    uint32_t count;
} NPCI_ENUM_OUTPUT;
typedef struct _NPCI_DRIVER_EXT {
    NPCI_DEVICE_INFO devices[NPCI_MAX_DEVICES];
    uint32_t         device_count;
    NB_LOCK          lock;
    NB_KERNEL_IFACE *kernel;
} NPCI_DRIVER_EXT;
#endif
