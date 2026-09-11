#include "nwatchdog/nwatchdog.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

static NB_STATUS drv_create(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS drv_close(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS drv_pnp(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS drv_power(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}

static NB_STATUS drv_devctl(NB_DEVICE_OBJECT *dev,NB_REQUEST *req){
    NWATCHDOG_DEVICE_EXT *ext=(NWATCHDOG_DEVICE_EXT*)dev->device_extension;
    if(!ext||!req)return NB_STATUS_INVALID_PARAMETER;
    switch(req->io_control_code){
    case NWATCHDOG_IOCTL_QUERY:{req->bytes_transferred=0;return NB_STATUS_SUCCESS;}
    case NWATCHDOG_IOCTL_START:{ext->initialized=1;return NB_STATUS_SUCCESS;}
    case NWATCHDOG_IOCTL_STOP:{ext->initialized=0;return NB_STATUS_SUCCESS;}
    default:return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS drv_read(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_NOT_SUPPORTED;}
static NB_STATUS drv_write(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_NOT_SUPPORTED;}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver,NB_KERNEL_IFACE *kernel){
    if(!driver||!kernel)return NB_STATUS_INVALID_PARAMETER;
    driver->kernel=kernel;
    NB_DISPATCH_TABLE dt={0};
    dt.create=drv_create;dt.close=drv_close;dt.pnp=drv_pnp;dt.power=drv_power;
    dt.device_control=drv_devctl;dt.read=drv_read;dt.write=drv_write;
    NB_STATUS st=nb_driver_register(driver,&dt);if(st!=NB_STATUS_SUCCESS)return st;
    NB_DEVICE_OBJECT *dev=NULL;
    st=nb_device_create(driver,&dev,"nwatchdog0",sizeof(NWATCHDOG_DEVICE_EXT));
    if(st!=NB_STATUS_SUCCESS)return st;
    NWATCHDOG_DEVICE_EXT *ext=(NWATCHDOG_DEVICE_EXT*)dev->device_extension;
    memset(ext,0,sizeof(*ext));ext->kernel=kernel;ext->device=dev;
    nb_lock_init(&ext->lock);
    NB_LOG_INFO(kernel,"nwatchdog","entry","Watchdog driver initialized");
    return NB_STATUS_SUCCESS;
}
