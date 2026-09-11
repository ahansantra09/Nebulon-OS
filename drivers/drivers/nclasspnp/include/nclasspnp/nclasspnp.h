#ifndef NCLASSPNP_H
#define NCLASSPNP_H
#include "nbdrv.h"

#define NCLASSPNP_MAX_DEVICES     64
#define NCLASSPNP_MAX_CLASSES     16
#define NCLASSPNP_MAX_DRIVERS_PER_CLASS 8

#define NCLASSPNP_IOCTL_QUERY           0x81090000
#define NCLASSPNP_IOCTL_START           0x81090004
#define NCLASSPNP_IOCTL_STOP            0x81090008
#define NCLASSPNP_IOCTL_ENUMERATE       0x8109000C
#define NCLASSPNP_IOCTL_BIND_DRIVER     0x81090010
#define NCLASSPNP_IOCTL_UNBIND_DRIVER   0x81090014
#define NCLASSPNP_IOCTL_GET_DEVICE_INFO 0x81090018
#define NCLASSPNP_IOCTL_GET_CLASS_INFO  0x8109001C

#pragma pack(push, 1)

typedef enum _NCLASSPNP_DEVICE_TYPE {
    NCLASSPNP_DEV_UNKNOWN = 0,
    NCLASSPNP_DEV_STORAGE,
    NCLASSPNP_DEV_USB,
    NCLASSPNP_DEV_DISPLAY,
    NCLASSPNP_DEV_KEYBOARD,
    NCLASSPNP_DEV_MOUSE,
    NCLASSPNP_DEV_NETWORK,
    NCLASSPNP_DEV_AUDIO,
    NCLASSPNP_DEV_SERIAL
} NCLASSPNP_DEVICE_TYPE;

typedef struct _NCLASSPNP_DEVICE_INFO {
    uint32_t               device_id;
    NCLASSPNP_DEVICE_TYPE  device_type;
    uint32_t               bus_number;
    uint32_t               slot_number;
    uint32_t               vendor_id;
    uint32_t               device_id_pci;
    char                   hardware_id[128];
    char                   instance_id[32];
    int                    started;
    int                    enabled;
} NCLASSPNP_DEVICE_INFO;

typedef struct _NCLASSPNP_CLASS_INFO {
    NCLASSPNP_DEVICE_TYPE  class_type;
    uint32_t               device_count;
    uint32_t               driver_count;
    char                   class_name[32];
} NCLASSPNP_CLASS_INFO;

typedef struct _NCLASSPNP_BIND_INPUT {
    NCLASSPNP_DEVICE_TYPE  class_type;
    char                   driver_name[64];
} NCLASSPNP_BIND_INPUT;

#pragma pack(pop)

typedef struct _NCLASSPNP_CLASS {
    NCLASSPNP_DEVICE_TYPE  type;
    char                   name[32];
    uint32_t               device_count;
    uint32_t               driver_count;
    char                   driver_names[NCLASSPNP_MAX_DRIVERS_PER_CLASS][64];
} NCLASSPNP_CLASS;

typedef struct _NCLASSPNP_DEVICE_EXT {
    NB_KERNEL_IFACE       *kernel;
    NB_DEVICE_OBJECT      *device;
    NB_LOCK                lock;
    int                    initialized;
    NCLASSPNP_CLASS        classes[NCLASSPNP_MAX_CLASSES];
    uint32_t               class_count;
    NCLASSPNP_DEVICE_INFO  devices[NCLASSPNP_MAX_DEVICES];
    uint32_t               device_count;
} NCLASSPNP_DEVICE_EXT;

#endif
