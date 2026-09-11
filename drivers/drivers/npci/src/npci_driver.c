#include "npci/npci.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

static inline void nb_outb(uint16_t p,uint8_t v){__asm__ volatile("outb %0,%1"::"a"(v),"Nd"(p));}
static inline uint8_t nb_inb(uint16_t p){uint8_t v;__asm__ volatile("inb %1,%0":"=a"(v):"Nd"(p));return v;}
static inline void nb_outw(uint16_t p,uint16_t v){__asm__ volatile("outw %0,%1"::"a"(v),"Nd"(p));}
static inline uint16_t nb_inw(uint16_t p){uint16_t v;__asm__ volatile("inw %1,%0":"=a"(v):"Nd"(p));return v;}
static inline void nb_outl(uint16_t p,uint32_t v){__asm__ volatile("outl %0,%1"::"a"(v),"Nd"(p));}
static inline uint32_t nb_inl(uint16_t p){uint32_t v;__asm__ volatile("inl %1,%0":"=a"(v):"Nd"(p));return v;}

static inline uint32_t pci_cfg_addr(uint8_t b,uint8_t d,uint8_t f,uint8_t o){
    return (1U<<31)|((uint32_t)b<<16)|((uint32_t)d<<11)|((uint32_t)f<<8)|(o&0xFC);
}
static inline uint32_t pci_r32(uint8_t b,uint8_t d,uint8_t f,uint8_t o){
    nb_outl(0xCF8,pci_cfg_addr(b,d,f,o));return nb_inl(0xCFC);
}
static inline uint16_t pci_r16(uint8_t b,uint8_t d,uint8_t f,uint8_t o){
    uint32_t v=pci_r32(b,d,f,o&~3u);return (uint16_t)((v>>((o&2)*8))&0xFFFF);
}
static inline uint8_t pci_r8(uint8_t b,uint8_t d,uint8_t f,uint8_t o){
    uint32_t v=pci_r32(b,d,f,o&~3u);return (uint8_t)((v>>((o&3)*8))&0xFF);
}
static inline void pci_w32(uint8_t b,uint8_t d,uint8_t f,uint8_t o,uint32_t v){
    nb_outl(0xCF8,pci_cfg_addr(b,d,f,o));nb_outl(0xCFC,v);
}

static void npc_enumerate(NPCI_DRIVER_EXT *ext){
    ext->device_count=0;
    for(uint16_t bus=0;bus<256;bus++){
        for(uint8_t dev=0;dev<32;dev++){
            if(pci_r16(bus,dev,0,0x00)==0xFFFF)continue;
            uint8_t ht=pci_r8(bus,dev,0,0x0E);uint32_t mf=(ht&0x80)?8:1;
            for(uint8_t func=0;func<mf;func++){
                uint16_t vid=pci_r16(bus,dev,func,0x00);
                if(vid==0xFFFF)continue;
                if(ext->device_count>=NPCI_MAX_DEVICES)return;
                NPCI_DEVICE_INFO *p=&ext->devices[ext->device_count++];
                memset(p,0,sizeof(*p));p->vendor_id=vid;
                p->device_id=pci_r16(bus,dev,func,0x02);
                p->class_code=pci_r8(bus,dev,func,0x0B);
                p->subclass=pci_r8(bus,dev,func,0x0A);
                p->prog_if=pci_r8(bus,dev,func,0x09);
                p->revision=pci_r8(bus,dev,func,0x08);
                for(int i=0;i<6;i++)p->bar[i]=pci_r32(bus,dev,func,0x10+i*4);
                p->interrupt_line=pci_r8(bus,dev,func,0x3C);
                p->interrupt_pin=pci_r8(bus,dev,func,0x3D);
                p->bus=bus;p->dev=dev;p->func=func;
                if(func==0&&!(ht&0x80))break;
            }
        }
    }
}

static NB_STATUS npc_devctl(NB_DEVICE_OBJECT *dev,NB_REQUEST *req){
    NPCI_DRIVER_EXT *ext=(NPCI_DRIVER_EXT*)dev->driver->driver_extension;
    if(!ext||!req->buffer)return NB_STATUS_INVALID_PARAMETER;
    switch(req->io_control_code){
    case NPCI_IOCTL_ENUMERATE:{
        if(req->buffer_length<sizeof(NPCI_ENUM_OUTPUT))return NB_STATUS_BUFFER_TOO_SMALL;
        NPCI_ENUM_OUTPUT *out=(NPCI_ENUM_OUTPUT*)req->buffer;memset(out,0,sizeof(*out));
        for(uint32_t i=0;i<ext->device_count&&i<NPCI_MAX_DEVICES;i++)
            memcpy(&out->devices[i],&ext->devices[i],sizeof(NPCI_DEVICE_INFO));
        out->count=ext->device_count;req->bytes_transferred=sizeof(NPCI_ENUM_OUTPUT);
        return NB_STATUS_SUCCESS;}
    case NPCI_IOCTL_FIND_DEVICE:{
        if(req->buffer_length<sizeof(NPCI_FIND_INPUT))return NB_STATUS_BUFFER_TOO_SMALL;
        NPCI_FIND_INPUT *in=(NPCI_FIND_INPUT*)req->buffer;
        for(uint32_t i=0;i<ext->device_count;i++){
            if(ext->devices[i].vendor_id==in->vendor_id&&ext->devices[i].device_id==in->device_id){
                if(req->buffer_length>=sizeof(NPCI_DEVICE_INFO))
                    memcpy(req->buffer,&ext->devices[i],sizeof(NPCI_DEVICE_INFO));
                req->bytes_transferred=sizeof(NPCI_DEVICE_INFO);return NB_STATUS_SUCCESS;}}
        return NB_STATUS_NOT_FOUND;}
    case NPCI_IOCTL_FIND_CLASS:{
        if(req->buffer_length<sizeof(NPCI_FIND_CLASS_INPUT))return NB_STATUS_BUFFER_TOO_SMALL;
        NPCI_FIND_CLASS_INPUT *in=(NPCI_FIND_CLASS_INPUT*)req->buffer;
        for(uint32_t i=0;i<ext->device_count;i++){
            if(ext->devices[i].class_code==in->class_code&&ext->devices[i].subclass==in->subclass){
                if(req->buffer_length>=sizeof(NPCI_DEVICE_INFO))
                    memcpy(req->buffer,&ext->devices[i],sizeof(NPCI_DEVICE_INFO));
                req->bytes_transferred=sizeof(NPCI_DEVICE_INFO);return NB_STATUS_SUCCESS;}}
        return NB_STATUS_NOT_FOUND;}
    case NPCI_IOCTL_CONFIG_READ:{
        if(req->buffer_length<sizeof(NPCI_CONFIG_READ_INPUT))return NB_STATUS_BUFFER_TOO_SMALL;
        NPCI_CONFIG_READ_INPUT *in=(NPCI_CONFIG_READ_INPUT*)req->buffer;
        uint32_t val=pci_r32(in->bus,in->dev,in->func,in->offset);
        if(req->buffer_length>=sizeof(uint32_t)){*(uint32_t*)req->buffer=val;req->bytes_transferred=4;}
        return NB_STATUS_SUCCESS;}
    case NPCI_IOCTL_CONFIG_WRITE:{
        if(req->buffer_length<sizeof(NPCI_CONFIG_WRITE_INPUT))return NB_STATUS_BUFFER_TOO_SMALL;
        NPCI_CONFIG_WRITE_INPUT *in=(NPCI_CONFIG_WRITE_INPUT*)req->buffer;
        pci_w32(in->bus,in->dev,in->func,in->offset,in->value);return NB_STATUS_SUCCESS;}
    default:return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS drv_create(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS drv_close(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS drv_read(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_NOT_SUPPORTED;}
static NB_STATUS drv_write(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_NOT_SUPPORTED;}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver,NB_KERNEL_IFACE *kernel){
    if(!driver||!kernel)return NB_STATUS_INVALID_PARAMETER;
    driver->kernel=kernel;
    NPCI_DRIVER_EXT *ext=(NPCI_DRIVER_EXT*)calloc(1,sizeof(NPCI_DRIVER_EXT));
    if(!ext)return NB_STATUS_INSUFFICIENT_RESOURCES;
    ext->kernel=kernel;nb_lock_init(&ext->lock);
    driver->driver_extension=ext;driver->extension_size=sizeof(NPCI_DRIVER_EXT);
    NB_DISPATCH_TABLE dt={0};dt.create=drv_create;dt.close=drv_close;
    dt.device_control=npc_devctl;dt.pnp=drv_create;dt.power=drv_create;
    dt.read=drv_read;dt.write=drv_write;
    NB_STATUS st=nb_driver_register(driver,&dt);if(st!=NB_STATUS_SUCCESS){free(ext);return st;}
    NB_DEVICE_OBJECT *dev=NULL;st=nb_device_create(driver,&dev,"npci0",0);
    if(st!=NB_STATUS_SUCCESS){free(ext);return st;}
    npc_enumerate(ext);
    NB_LOG_INFO(kernel,"npci","entry","PCI bus driver initialized");
    return NB_STATUS_SUCCESS;
}
