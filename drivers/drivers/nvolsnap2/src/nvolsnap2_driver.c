#include "nvolsnap2/nvolsnap2.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>
static NB_STATUS d_create(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS d_close(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS d_pnp(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS d_power(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS d_devctl(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_NOT_SUPPORTED;}
static NB_STATUS d_read(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_NOT_SUPPORTED;}
static NB_STATUS d_write(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_NOT_SUPPORTED;}
NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver,NB_KERNEL_IFACE *kernel){
    if(!driver||!kernel)return NB_STATUS_INVALID_PARAMETER;
    driver->kernel=kernel;
    NB_DISPATCH_TABLE dt={0};dt.create=d_create;dt.close=d_close;dt.pnp=d_pnp;dt.power=d_power;
    dt.device_control=d_devctl;dt.read=d_read;dt.write=d_write;
    NB_STATUS st=nb_driver_register(driver,&dt);if(st!=NB_STATUS_SUCCESS)return st;
    NB_DEVICE_OBJECT *dev=NULL;st=nb_device_create(driver,&dev,"nvolsnap20",sizeof(NVOLSNAP2_DEVICE_EXT));
    if(st!=NB_STATUS_SUCCESS)return st;
    NVOLSNAP2_DEVICE_EXT *ext=(NVOLSNAP2_DEVICE_EXT*)dev->device_extension;
    memset(ext,0,sizeof(*ext));ext->kernel=kernel;ext->device=dev;nb_lock_init(&ext->lock);
    NB_LOG_INFO(kernel,"nvolsnap2","entry","nvolsnap2 driver initialized");
    return NB_STATUS_SUCCESS;
}
