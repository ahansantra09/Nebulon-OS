#include "pata/pata.h"
#include "nbdrv.h"
#include <stdlib.h>
#include <string.h>

static inline void nb_outb(uint16_t p, uint8_t v){__asm__ volatile("outb %0,%1"::"a"(v),"Nd"(p));}
static inline uint8_t nb_inb(uint16_t p){uint8_t v;__asm__ volatile("inb %1,%0":"=a"(v):"Nd"(p));return v;}
static inline void nb_outw(uint16_t p, uint16_t v){__asm__ volatile("outw %0,%1"::"a"(v),"Nd"(p));}
static inline uint16_t nb_inw(uint16_t p){uint16_t v;__asm__ volatile("inw %1,%0":"=a"(v):"Nd"(p));return v;}

static int pata_wait_ready(uint16_t base){
    uint32_t t=1000000;while(t--){if(!(nb_inb(base+PATA_REG_STATUS)&PATA_STATUS_BSY))return 0;}return -1;
}
static int pata_wait_drq(uint16_t base){
    uint32_t t=1000000;
    while(t--){
        uint8_t s=nb_inb(base+PATA_REG_STATUS);
        if(s&PATA_STATUS_ERR) return -1;
        if(s&PATA_STATUS_DF) return -1;
        if(s&PATA_STATUS_DRQ) return 0;
    }
    return -1;
}
static void pata_soft_reset(uint16_t ctrl){nb_outb(ctrl,0x04);for(volatile int i=0;i<5000;i++){}nb_outb(ctrl,0x00);for(volatile int i=0;i<5000;i++){}}

static int pata_identify(uint16_t base,uint8_t drive,uint64_t *out_sectors,int *out_lba48){
    nb_outb(base+PATA_REG_DRIVE_HEAD,0xA0|(drive<<4));for(volatile int i=0;i<1000;i++){}
    nb_outb(base+PATA_REG_SECCOUNT,0);nb_outb(base+PATA_REG_LBA_LO,0);
    nb_outb(base+PATA_REG_LBA_MID,0);nb_outb(base+PATA_REG_LBA_HI,0);
    nb_outb(base+PATA_REG_COMMAND,PATA_CMD_IDENTIFY);
    for(volatile int i=0;i<10000;i++){}
    uint8_t st=nb_inb(base+PATA_REG_STATUS);if(st==0)return -1;
    if(pata_wait_drq(base)!=0)return -1;
    uint16_t id[256];for(int i=0;i<256;i++)id[i]=nb_inw(base+PATA_REG_DATA);
    uint32_t sec28=((uint32_t)id[61]<<16)|id[60];
    *out_sectors=sec28;*out_lba48=0;
    if(id[83]&(1<<10)){uint64_t sec48=((uint64_t)id[103]<<48)|((uint64_t)id[102]<<32)|((uint64_t)id[101]<<16)|id[100];
    if(sec48>*out_sectors){*out_sectors=sec48;*out_lba48=1;}}
    return 0;
}

static int pata_read_pio(uint16_t base,uint64_t lba,uint32_t count,void *buf){
    uint8_t *dst=(uint8_t*)buf;
    for(uint32_t s=0;s<count;s++){uint64_t l=lba+s;
    if(pata_wait_ready(base)!=0)return -1;
    nb_outb(base+PATA_REG_DRIVE_HEAD,0xE0|((l>>24)&0x0F));
    nb_outb(base+PATA_REG_SECCOUNT,1);nb_outb(base+PATA_REG_LBA_LO,(uint8_t)(l&0xFF));
    nb_outb(base+PATA_REG_LBA_MID,(uint8_t)((l>>8)&0xFF));nb_outb(base+PATA_REG_LBA_HI,(uint8_t)((l>>16)&0xFF));
    nb_outb(base+PATA_REG_COMMAND,PATA_CMD_READ_PIO);if(pata_wait_drq(base)!=0)return -1;
    for(int i=0;i<256;i++){uint16_t w=nb_inw(base+PATA_REG_DATA);
    dst[s*512+i*2]=(uint8_t)(w&0xFF);dst[s*512+i*2+1]=(uint8_t)(w>>8);}}return 0;
}

static int pata_write_pio(uint16_t base,uint64_t lba,uint32_t count,const void *buf){
    const uint8_t *src=(const uint8_t*)buf;
    for(uint32_t s=0;s<count;s++){uint64_t l=lba+s;
    if(pata_wait_ready(base)!=0)return -1;
    nb_outb(base+PATA_REG_DRIVE_HEAD,0xE0|((l>>24)&0x0F));
    nb_outb(base+PATA_REG_SECCOUNT,1);nb_outb(base+PATA_REG_LBA_LO,(uint8_t)(l&0xFF));
    nb_outb(base+PATA_REG_LBA_MID,(uint8_t)((l>>8)&0xFF));nb_outb(base+PATA_REG_LBA_HI,(uint8_t)((l>>16)&0xFF));
    nb_outb(base+PATA_REG_COMMAND,PATA_CMD_WRITE_PIO);if(pata_wait_drq(base)!=0)return -1;
    for(int i=0;i<256;i++){uint16_t w=(uint16_t)src[s*512+i*2]|((uint16_t)src[s*512+i*2+1]<<8);
    nb_outw(base+PATA_REG_DATA,w);}
    nb_outb(base+PATA_REG_COMMAND,PATA_CMD_FLUSH);pata_wait_ready(base);}return 0;
}

static void pata_probe_channel(PATA_CHANNEL *ch){
    pata_soft_reset(ch->ctrl);nb_outb(ch->ctrl,0x02);
    uint64_t sec=0;int lba48=0;
    if(pata_identify(ch->base,0,&sec,&lba48)==0){ch->present=1;ch->sectors=sec;ch->lba48=lba48;
    ch->sector_size=512;ch->heads=16;ch->spt=63;ch->cylinders=(uint16_t)(sec/(16*63));}
}

static NB_STATUS pata_devctl(NB_DEVICE_OBJECT *dev,NB_REQUEST *req){
    PATA_DEVICE_EXT *ext=(PATA_DEVICE_EXT*)dev->device_extension;
    if(!ext||!req)return NB_STATUS_INVALID_PARAMETER;
    switch(req->io_control_code){
    case PATA_IOCTL_GET_GEOMETRY:{
        if(req->buffer_length<sizeof(PATA_GEOMETRY))return NB_STATUS_BUFFER_TOO_SMALL;
        PATA_GEOMETRY *g=(PATA_GEOMETRY*)req->buffer;memset(g,0,sizeof(*g));
        PATA_CHANNEL *ch=&ext->channels[0];if(!ch->present)return NB_STATUS_NO_MEDIA;
        g->total_sectors=ch->sectors;g->bytes_per_sector=ch->sector_size;
        g->heads=ch->heads;g->sectors_per_track=ch->spt;g->cylinders=ch->cylinders;
        req->bytes_transferred=sizeof(PATA_GEOMETRY);return NB_STATUS_SUCCESS;}
    case PATA_IOCTL_READ_SECTORS:{
        if(req->buffer_length<sizeof(PATA_RW_INPUT))return NB_STATUS_BUFFER_TOO_SMALL;
        PATA_RW_INPUT *in=(PATA_RW_INPUT*)req->buffer;
        PATA_CHANNEL *ch=&ext->channels[0];if(!ch->present)return NB_STATUS_NO_MEDIA;
        if(pata_read_pio(ch->base,in->lba,in->count,in->buffer)!=0)return NB_STATUS_DEVICE_ERROR;
        req->bytes_transferred=in->count*512;return NB_STATUS_SUCCESS;}
    case PATA_IOCTL_WRITE_SECTORS:{
        if(req->buffer_length<sizeof(PATA_RW_INPUT))return NB_STATUS_BUFFER_TOO_SMALL;
        PATA_RW_INPUT *in=(PATA_RW_INPUT*)req->buffer;
        PATA_CHANNEL *ch=&ext->channels[0];if(!ch->present)return NB_STATUS_NO_MEDIA;
        if(pata_write_pio(ch->base,in->lba,in->count,in->buffer)!=0)return NB_STATUS_DEVICE_ERROR;
        req->bytes_transferred=in->count*512;return NB_STATUS_SUCCESS;}
    case PATA_IOCTL_IDENTIFY:{
        PATA_CHANNEL *ch=&ext->channels[0];if(!ch->present)return NB_STATUS_NO_MEDIA;
        req->bytes_transferred=0;return NB_STATUS_SUCCESS;}
    default:return NB_STATUS_NOT_SUPPORTED;
    }
}

static NB_STATUS pata_drv_create(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS pata_drv_close(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS pata_drv_pnp(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}
static NB_STATUS pata_drv_power(NB_DEVICE_OBJECT *d,NB_REQUEST *r){(void)d;(void)r;return NB_STATUS_SUCCESS;}

NB_STATUS nb_driver_entry(NB_DRIVER_OBJECT *driver,NB_KERNEL_IFACE *kernel){
    if(!driver||!kernel)return NB_STATUS_INVALID_PARAMETER;
    driver->kernel=kernel;
    PATA_DEVICE_EXT *ext=(PATA_DEVICE_EXT*)calloc(1,sizeof(PATA_DEVICE_EXT));
    if(!ext)return NB_STATUS_INSUFFICIENT_RESOURCES;
    ext->kernel=kernel;ext->channels[0].base=PATA_PRIMARY_CMD;ext->channels[0].ctrl=PATA_PRIMARY_CTRL;
    ext->channels[0].sector_size=512;ext->channels[1].base=PATA_SECONDARY_CMD;
    ext->channels[1].ctrl=PATA_SECONDARY_CTRL;ext->channels[1].sector_size=512;
    driver->driver_extension=ext;driver->extension_size=sizeof(PATA_DEVICE_EXT);
    NB_DISPATCH_TABLE dt={0};dt.create=pata_drv_create;dt.close=pata_drv_close;
    dt.device_control=pata_devctl;dt.pnp=pata_drv_pnp;dt.power=pata_drv_power;
    NB_STATUS st=nb_driver_register(driver,&dt);if(st!=NB_STATUS_SUCCESS){free(ext);return st;}
    NB_DEVICE_OBJECT *dev=NULL;st=nb_device_create(driver,&dev,"pata0",0);
    if(st!=NB_STATUS_SUCCESS){free(ext);return st;}
    pata_probe_channel(&ext->channels[0]);pata_probe_channel(&ext->channels[1]);
    NB_LOG_INFO(kernel,"pata","entry","PATA driver initialized");
    return NB_STATUS_SUCCESS;
}
