/*
 * ============================================================
 * Nebulon Kernel
 *
 * File: kmain.c
 *
 * Purpose: Core kernel entry point.
 *   - Driver Manager: loads/registers/tracks .nbdrv drivers
 *   - I/O Manager: creates/dispatches I/O requests
 *   - Block I/O: IDE port-I/O sector read/write for QEMU
 *   - PCI: config-space enumeration
 *   - ELF loader: parses .nbdrv shared objects
 * ============================================================
 */

#include "../../nkrn/include/nkrn.h"
#include "idt.h"
#include "nbdrv_common.h"
#include "nbdrv.h"


/* ================================================================
 *  Port I/O
 * ================================================================ */

static inline void outb(uint16_t port, uint8_t val)
{
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port)
{
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline void outw(uint16_t port, uint16_t val)
{
    __asm__ volatile("outw %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint16_t inw(uint16_t port)
{
    uint16_t val;
    __asm__ volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline void outl(uint16_t port, uint32_t val)
{
    __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint32_t inl(uint16_t port)
{
    uint32_t val;
    __asm__ volatile("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}


/* ================================================================
 *  Serial debug output
 * ================================================================ */

static void serial_putc(char c)
{
    while ((inb(0x3FD) & 0x20) == 0) {}
    outb(0x3F8, c);
}

static void serial_puts(const char *s)
{
    for (const char *p = s; *p; p++)
        serial_putc(*p);
}

static void serial_puthex64(uint64_t val)
{
    serial_puts("0x");
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 60; i >= 0; i -= 4)
        serial_putc(hex[(val >> i) & 0xF]);
}

static void serial_puthex32(uint32_t val)
{
    serial_puts("0x");
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 28; i >= 0; i -= 4)
        serial_putc(hex[(val >> i) & 0xF]);
}

static void serial_putdec(uint64_t val)
{
    char buf[21];
    int i = 20;
    buf[i] = '\0';
    if (val == 0) { buf[--i] = '0'; }
    else { while (val > 0) { buf[--i] = '0' + (val % 10); val /= 10; } }
    serial_puts(buf + i);
}


/* ================================================================
 *  ELF64 Types (freestanding)
 * ================================================================ */

#define PT_DYNAMIC 2
#define PT_LOAD    1

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} Elf64_Sym;

typedef struct {
    uint64_t d_tag;
    union {
        uint64_t d_val;
        uint64_t d_ptr;
    } d_un;
} Elf64_Dyn;

#define DT_NULL     0
#define DT_NEEDED   1
#define DT_STRTAB   5
#define DT_SYMTAB   6
#define DT_STRSZ    10
#define DT_HASH     4
#define DT_RELA     7
#define DT_RELASZ   8
#define DT_RELAENT  9
#define DT_PLTGOT   3
#define DT_JMPREL   23
#define DT_PLTRELSZ 2
#define DT_GNU_HASH 0x6ffffef5

#define R_X86_64_RELATIVE  8

typedef struct {
    uint32_t nbucket;
    uint32_t nchain;
} Elf_Hash;


/* ================================================================
 *  UEFI Memory Map Types
 * ================================================================ */

#define EfiConventionalMemory  7

typedef struct {
    uint32_t Type;
    uint32_t Pad;
    uint64_t PhysicalStart;
    uint64_t VirtualStart;
    uint64_t NumberOfPages;
    uint64_t Attribute;
} EFI_MEMORY_DESCRIPTOR;


/* ================================================================
 *  PCI Configuration Space
 * ================================================================ */

#define PCI_CONFIG_ADDR  0xCF8
#define PCI_CONFIG_DATA  0xCFC

#define PCI_VENDOR_ID     0x00
#define PCI_DEVICE_ID     0x02
#define PCI_COMMAND       0x04
#define PCI_STATUS        0x06
#define PCI_REVISION_ID   0x08
#define PCI_PROG_IF       0x09
#define PCI_SUBCLASS      0x0A
#define PCI_CLASS         0x0B
#define PCI_CACHE_LINE    0x0C
#define PCI_LATENCY       0x0D
#define PCI_HEADER_TYPE   0x0E
#define PCI_BAR0          0x10
#define PCI_BAR1          0x14
#define PCI_BAR2          0x18
#define PCI_BAR3          0x1C
#define PCI_BAR4          0x20
#define PCI_BAR5          0x24
#define PCI_INTERRUPT_LINE 0x3C
#define PCI_INTERRUPT_PIN  0x3D

typedef struct {
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t  class_code;
    uint8_t  subclass;
    uint8_t  prog_if;
    uint8_t  revision;
    uint32_t bar[6];
    uint8_t  interrupt_line;
    uint8_t  interrupt_pin;
    uint8_t  bus;
    uint8_t  device;
    uint8_t  function;
} PCI_DEVICE;

#define MAX_PCI_DEVICES 32

static PCI_DEVICE g_pci_devices[MAX_PCI_DEVICES];
static uint32_t   g_pci_device_count = 0;

static uint32_t pci_config_read32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t offset)
{
    uint32_t addr = (1U << 31) |
                    ((uint32_t)bus << 16) |
                    ((uint32_t)dev << 11) |
                    ((uint32_t)func << 8) |
                    (offset & 0xFC);
    outl(PCI_CONFIG_ADDR, addr);
    return inl(PCI_CONFIG_DATA);
}

static uint16_t pci_config_read16(uint8_t bus, uint8_t dev, uint8_t func, uint8_t offset)
{
    uint32_t val = pci_config_read32(bus, dev, func, offset & ~3u);
    return (uint16_t)((val >> ((offset & 2) * 8)) & 0xFFFF);
}

static uint8_t pci_config_read8(uint8_t bus, uint8_t dev, uint8_t func, uint8_t offset)
{
    uint32_t val = pci_config_read32(bus, dev, func, offset & ~3u);
    return (uint8_t)((val >> ((offset & 3) * 8)) & 0xFF);
}

static void pci_config_write32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t offset, uint32_t val)
{
    uint32_t addr = (1U << 31) |
                    ((uint32_t)bus << 16) |
                    ((uint32_t)dev << 11) |
                    ((uint32_t)func << 8) |
                    (offset & 0xFC);
    outl(PCI_CONFIG_ADDR, addr);
    outl(PCI_CONFIG_DATA, val);
}

static void pci_enumerate(void)
{
    serial_puts("[KERNEL] PCI enumeration...\r\n");
    g_pci_device_count = 0;

    for (uint16_t bus = 0; bus < 256; bus++) {
        for (uint8_t dev = 0; dev < 32; dev++) {
            uint16_t vendor = pci_config_read16(bus, dev, 0, PCI_VENDOR_ID);
            if (vendor == 0xFFFF) continue;

            uint32_t max_func = 1;
            uint8_t header_type = pci_config_read8(bus, dev, 0, PCI_HEADER_TYPE);
            if (header_type & 0x80) max_func = 8;

            for (uint8_t func = 0; func < max_func; func++) {
                vendor = pci_config_read16(bus, dev, func, PCI_VENDOR_ID);
                if (vendor == 0xFFFF) continue;

                if (g_pci_device_count >= MAX_PCI_DEVICES) return;

                PCI_DEVICE *p = &g_pci_devices[g_pci_device_count];
                p->vendor_id = vendor;
                p->device_id = pci_config_read16(bus, dev, func, PCI_DEVICE_ID);
                p->class_code = pci_config_read8(bus, dev, func, PCI_CLASS);
                p->subclass = pci_config_read8(bus, dev, func, PCI_SUBCLASS);
                p->prog_if = pci_config_read8(bus, dev, func, PCI_PROG_IF);
                p->revision = pci_config_read8(bus, dev, func, PCI_REVISION_ID);
                p->bar[0] = pci_config_read32(bus, dev, func, PCI_BAR0);
                p->bar[1] = pci_config_read32(bus, dev, func, PCI_BAR1);
                p->bar[2] = pci_config_read32(bus, dev, func, PCI_BAR2);
                p->bar[3] = pci_config_read32(bus, dev, func, PCI_BAR3);
                p->bar[4] = pci_config_read32(bus, dev, func, PCI_BAR4);
                p->bar[5] = pci_config_read32(bus, dev, func, PCI_BAR5);
                p->interrupt_line = pci_config_read8(bus, dev, func, PCI_INTERRUPT_LINE);
                p->interrupt_pin = pci_config_read8(bus, dev, func, PCI_INTERRUPT_PIN);
                p->bus = bus;
                p->device = dev;
                p->function = func;

                serial_puts("  PCI: ");
                serial_puthex32((uint32_t)vendor);
                serial_puts(":");
                serial_puthex32(p->device_id);
                serial_puts(" class=");
                serial_puthex32((uint32_t)p->class_code);
                serial_puts(".");
                serial_puthex32((uint32_t)p->subclass);
                serial_puts(" prog=");
                serial_puthex32((uint32_t)p->prog_if);
                serial_puts(" bar0=");
                serial_puthex32(p->bar[0]);
                serial_puts(" irq=");
                serial_putdec(p->interrupt_line);
                serial_puts("\r\n");

                g_pci_device_count++;

                if (func == 0 && !(header_type & 0x80)) break;
            }
        }
    }
    serial_puts("[KERNEL] PCI: ");
    serial_putdec(g_pci_device_count);
    serial_puts(" devices found\r\n");
}


/* ================================================================
 *  IDE / PATA Block I/O
 *
 *  Primary channel: command base 0x1F0, control 0x3F6
 *  Secondary channel: command base 0x170, control 0x376
 * ================================================================ */

#define IDE_PRIMARY_CMD    0x1F0
#define IDE_PRIMARY_CTRL   0x3F6
#define IDE_SECONDARY_CMD  0x170
#define IDE_SECONDARY_CTRL 0x376

/* IDE registers (offset from base) */
#define IDE_REG_DATA        0
#define IDE_REG_ERROR       1
#define IDE_REG_SECCOUNT    2
#define IDE_REG_LBA_LO      3
#define IDE_REG_LBA_MID     4
#define IDE_REG_LBA_HI      5
#define IDE_REG_DRIVE_HEAD  6
#define IDE_REG_STATUS      7
#define IDE_REG_COMMAND     7

/* Status bits */
#define IDE_STATUS_ERR      0x01
#define IDE_STATUS_DRQ      0x08
#define IDE_STATUS_SRV      0x10
#define IDE_STATUS_DF       0x20
#define IDE_STATUS_RDY      0x40
#define IDE_STATUS_BSY      0x80

/* Commands */
#define IDE_CMD_READ_PIO    0x20
#define IDE_CMD_WRITE_PIO   0x30
#define IDE_CMD_IDENTIFY    0xEC
#define IDE_CMD_FLUSH       0xE7

#define IDE_TIMEOUT 1000000

typedef struct {
    uint16_t base;
    uint16_t ctrl;
    int      present;
    uint64_t sectors;
    uint16_t sector_size;
} IDE_CHANNEL;

static IDE_CHANNEL g_ide_channels[2];
static int g_ide_initialized = 0;

static int ide_wait_ready(uint16_t base)
{
    uint32_t timeout = IDE_TIMEOUT;
    while (timeout--) {
        uint8_t st = inb(base + IDE_REG_STATUS);
        if (!(st & IDE_STATUS_BSY)) return 0;
    }
    return -1;
}

static int ide_wait_drq(uint16_t base)
{
    uint32_t timeout = IDE_TIMEOUT;
    while (timeout--) {
        uint8_t st = inb(base + IDE_REG_STATUS);
        if (st & IDE_STATUS_ERR) return -1;
        if (st & IDE_STATUS_DF) return -1;
        if (st & IDE_STATUS_DRQ) return 0;
    }
    return -1;
}

static void ide_select_drive(uint16_t base, uint8_t drive)
{
    outb(base + IDE_REG_DRIVE_HEAD, 0xA0 | (drive << 4));
    for (volatile int i = 0; i < 1000; i++) {}
}

static void ide_soft_reset(uint16_t ctrl)
{
    outb(ctrl, 0x04);
    for (volatile int i = 0; i < 5000; i++) {}
    outb(ctrl, 0x00);
    for (volatile int i = 0; i < 5000; i++) {}
}

static int ide_identify(uint16_t base, uint8_t drive, uint64_t *out_sectors)
{
    ide_select_drive(base, drive);
    outb(base + IDE_REG_SECCOUNT, 0);
    outb(base + IDE_REG_LBA_LO, 0);
    outb(base + IDE_REG_LBA_MID, 0);
    outb(base + IDE_REG_LBA_HI, 0);
    outb(base + IDE_REG_COMMAND, IDE_CMD_IDENTIFY);

    for (volatile int i = 0; i < 10000; i++) {}

    uint8_t st = inb(base + IDE_REG_STATUS);
    if (st == 0) return -1;

    if (ide_wait_drq(base) != 0) return -1;

    uint16_t identify[256];
    for (int i = 0; i < 256; i++)
        identify[i] = inw(base + IDE_REG_DATA);

    /* Word 60-61: total addressable sectors (28-bit LBA) */
    uint32_t sectors_28 = ((uint32_t)identify[61] << 16) | identify[60];
    *out_sectors = sectors_28;

    /* Check for LBA48 support (word 83, bit 10) */
    if (identify[83] & (1 << 10)) {
        /* Word 100-103: 48-bit total sectors */
        uint64_t sectors_48 = ((uint64_t)identify[103] << 48) |
                              ((uint64_t)identify[102] << 32) |
                              ((uint64_t)identify[101] << 16) |
                              identify[100];
        if (sectors_48 > 0) *out_sectors = sectors_48;
    }

    return 0;
}

static int ide_read_sectors_pio(uint16_t base, uint64_t lba, uint32_t count, void *buf)
{
    uint8_t *dst = (uint8_t *)buf;

    for (uint32_t s = 0; s < count; s++) {
        uint64_t lba_s = lba + s;

        if (ide_wait_ready(base) != 0) return -1;

        outb(base + IDE_REG_DRIVE_HEAD, 0xE0 | ((lba_s >> 24) & 0x0F));
        outb(base + IDE_REG_SECCOUNT, 1);
        outb(base + IDE_REG_LBA_LO, (uint8_t)(lba_s & 0xFF));
        outb(base + IDE_REG_LBA_MID, (uint8_t)((lba_s >> 8) & 0xFF));
        outb(base + IDE_REG_LBA_HI, (uint8_t)((lba_s >> 16) & 0xFF));
        outb(base + IDE_REG_COMMAND, IDE_CMD_READ_PIO);

        if (ide_wait_drq(base) != 0) return -1;

        for (int i = 0; i < 256; i++) {
            uint16_t w = inw(base + IDE_REG_DATA);
            dst[s * 512 + i * 2]     = (uint8_t)(w & 0xFF);
            dst[s * 512 + i * 2 + 1] = (uint8_t)(w >> 8);
        }
    }
    return 0;
}

static int ide_write_sectors_pio(uint16_t base, uint64_t lba, uint32_t count, const void *buf)
{
    const uint8_t *src = (const uint8_t *)buf;

    for (uint32_t s = 0; s < count; s++) {
        uint64_t lba_s = lba + s;

        if (ide_wait_ready(base) != 0) return -1;

        outb(base + IDE_REG_DRIVE_HEAD, 0xE0 | ((lba_s >> 24) & 0x0F));
        outb(base + IDE_REG_SECCOUNT, 1);
        outb(base + IDE_REG_LBA_LO, (uint8_t)(lba_s & 0xFF));
        outb(base + IDE_REG_LBA_MID, (uint8_t)((lba_s >> 8) & 0xFF));
        outb(base + IDE_REG_LBA_HI, (uint8_t)((lba_s >> 16) & 0xFF));
        outb(base + IDE_REG_COMMAND, IDE_CMD_WRITE_PIO);

        if (ide_wait_drq(base) != 0) return -1;

        for (int i = 0; i < 256; i++) {
            uint16_t w = (uint16_t)src[s * 512 + i * 2] |
                         ((uint16_t)src[s * 512 + i * 2 + 1] << 8);
            outw(base + IDE_REG_DATA, w);
        }

        /* Flush */
        outb(base + IDE_REG_COMMAND, IDE_CMD_FLUSH);
        ide_wait_ready(base);
    }
    return 0;
}

static void ide_init(void)
{
    serial_puts("[KERNEL] IDE init...\r\n");

    /* Primary channel */
    g_ide_channels[0].base = IDE_PRIMARY_CMD;
    g_ide_channels[0].ctrl = IDE_PRIMARY_CTRL;
    g_ide_channels[0].present = 0;
    g_ide_channels[0].sector_size = 512;

    /* Secondary channel */
    g_ide_channels[1].base = IDE_SECONDARY_CMD;
    g_ide_channels[1].ctrl = IDE_SECONDARY_CTRL;
    g_ide_channels[1].present = 0;
    g_ide_channels[1].sector_size = 512;

    /* Soft reset both channels */
    ide_soft_reset(IDE_PRIMARY_CTRL);
    ide_soft_reset(IDE_SECONDARY_CTRL);

    /* Disable interrupts (polling mode) */
    outb(IDE_PRIMARY_CTRL, 0x02);
    outb(IDE_SECONDARY_CTRL, 0x02);

    /* Probe primary master */
    {
        uint64_t sectors = 0;
        ide_select_drive(IDE_PRIMARY_CMD, 0);
        for (volatile int i = 0; i < 10000; i++) {}
        if (ide_identify(IDE_PRIMARY_CMD, 0, &sectors) == 0) {
            g_ide_channels[0].present = 1;
            g_ide_channels[0].sectors = sectors;
            serial_puts("  IDE primary master: ");
            serial_putdec(sectors);
            serial_puts(" sectors (");
            serial_putdec(sectors / 2048);
            serial_puts(" MB)\r\n");
        }
    }

    /* Probe primary slave */
    {
        uint64_t sectors = 0;
        if (ide_identify(IDE_PRIMARY_CMD, 1, &sectors) == 0) {
            g_ide_channels[0].present = 1;
            serial_puts("  IDE primary slave: ");
            serial_putdec(sectors);
            serial_puts(" sectors\r\n");
        }
    }

    g_ide_initialized = 1;
    serial_puts("[KERNEL] IDE init complete\r\n");
}


/* ================================================================
 *  Kernel Block I/O Interface
 * ================================================================ */

static NB_STATUS k_read_sectors(uint64_t lba, uint32_t count, void *buf)
{
    if (!g_ide_initialized) return NB_STATUS_DEVICE_ERROR;
    if (!g_ide_channels[0].present) return NB_STATUS_NO_MEDIA;
    if (!buf) return NB_STATUS_INVALID_PARAMETER;

    /* Try primary master (ide_read_sectors_pio) */
    uint16_t base = g_ide_channels[0].base;
    if (ide_read_sectors_pio(base, lba, count, buf) == 0)
        return NB_STATUS_SUCCESS;

    return NB_STATUS_DEVICE_ERROR;
}

static NB_STATUS k_write_sectors(uint64_t lba, uint32_t count, const void *buf)
{
    if (!g_ide_initialized) return NB_STATUS_DEVICE_ERROR;
    if (!g_ide_channels[0].present) return NB_STATUS_NO_MEDIA;
    if (!buf) return NB_STATUS_INVALID_PARAMETER;

    uint16_t base = g_ide_channels[0].base;
    if (ide_write_sectors_pio(base, lba, count, buf) == 0)
        return NB_STATUS_SUCCESS;

    return NB_STATUS_DEVICE_ERROR;
}


/* ================================================================
 *  Minimal Heap Allocator
 * ================================================================ */

typedef struct _heap_block {
    uint32_t           size;
    int                free;
    struct _heap_block *next;
} heap_block_t;

#define HEAP_BLOCK_HDR_SIZE  sizeof(heap_block_t)
#define HEAP_MIN_BLOCK       16

static heap_block_t *heap_head = NULL;
static uint8_t      *heap_base = NULL;
static uint64_t      heap_size = 0;

static void heap_init(uint64_t base, uint64_t size)
{
    heap_base = (uint8_t *)base;
    heap_size = size;
    heap_head = (heap_block_t *)heap_base;
    heap_head->size = (uint32_t)(size - HEAP_BLOCK_HDR_SIZE);
    heap_head->free = 1;
    heap_head->next = NULL;
}

static void *heap_alloc(uint32_t size)
{
    heap_block_t *cur = heap_head;
    while (cur) {
        if (cur->free && cur->size >= size) {
            if (cur->size >= size + HEAP_BLOCK_HDR_SIZE + HEAP_MIN_BLOCK) {
                heap_block_t *new_block =
                    (heap_block_t *)((uint8_t *)cur + HEAP_BLOCK_HDR_SIZE + size);
                new_block->size = cur->size - size - HEAP_BLOCK_HDR_SIZE;
                new_block->free = 1;
                new_block->next = cur->next;
                cur->next = new_block;
                cur->size = size;
            }
            cur->free = 0;
            return (void *)((uint8_t *)cur + HEAP_BLOCK_HDR_SIZE);
        }
        cur = cur->next;
    }
    return NULL;
}

static void heap_free(void *ptr)
{
    if (!ptr) return;
    heap_block_t *block =
        (heap_block_t *)((uint8_t *)ptr - HEAP_BLOCK_HDR_SIZE);
    block->free = 1;
    if (block->next && block->next->free) {
        block->size += HEAP_BLOCK_HDR_SIZE + block->next->size;
        block->next = block->next->next;
    }
}

static void *kalloc_pool(uint32_t size) { return heap_alloc(size); }

static void *kalloc_zero_pool(uint32_t size)
{
    void *p = heap_alloc(size);
    if (p) {
        uint8_t *bp = (uint8_t *)p;
        for (uint32_t i = 0; i < size; i++) bp[i] = 0;
    }
    return p;
}

static void kfree_pool(void *ptr) { heap_free(ptr); }


/* ================================================================
 *  Kernel-side libc stubs for PLT/GOT resolution
 * ================================================================ */

static void *k_builtin_memset(void *s, int c, unsigned long n)
{
    uint8_t *p = (uint8_t *)s;
    for (unsigned long i = 0; i < n; i++) p[i] = (uint8_t)c;
    return s;
}

static void *k_builtin_memcpy(void *dst, const void *src, unsigned long n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (unsigned long i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

static unsigned long k_builtin_strlen(const char *s)
{
    unsigned long len = 0;
    while (*s++) len++;
    return len;
}

static int k_strcmp(const char *a, const char *b)
{
    while (*a && *b && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static char *k_strncpy(char *dst, const char *src, unsigned long n)
{
    unsigned long i;
    for (i = 0; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = '\0';
    return dst;
}

static void __stack_chk_fail(void)
{
    serial_puts("[KERNEL] PANIC: stack smashing detected\r\n");
    for (;;) __asm__ volatile("cli\nhlt");
}

static void *kernel_calloc(uint32_t nmemb, uint32_t size)
{
    return kalloc_zero_pool(nmemb * size);
}


/* ================================================================
 *  MMIO Access Stubs
 * ================================================================ */

static void k_mmio_write32(void *virt, uint32_t value)
{
    *(volatile uint32_t *)virt = value;
}

static uint32_t k_mmio_read32(void *virt)
{
    return *(volatile uint32_t *)virt;
}

static void k_mmio_write64(void *virt, uint64_t value)
{
    *(volatile uint64_t *)virt = value;
}

static uint64_t k_mmio_read64(void *virt)
{
    return *(volatile uint64_t *)virt;
}

static void k_mmio_write8(void *virt, uint8_t value)
{
    *(volatile uint8_t *)virt = value;
}

static uint8_t k_mmio_read8(void *virt)
{
    return *(volatile uint8_t *)virt;
}


/* ================================================================
 *  I/O Port Access Stubs
 * ================================================================ */

static void k_io_write8(uint16_t port, uint8_t value)
{
    outb(port, value);
}

static uint8_t k_io_read8(uint16_t port)
{
    return inb(port);
}

static void k_io_write32(uint16_t port, uint32_t value)
{
    outl(port, value);
}

static uint32_t k_io_read32(uint16_t port)
{
    return inl(port);
}


/* ================================================================
 *  Physical Memory Mapping Stubs
 *  On x86_64 identity-mapped (UEFI), just return the physical addr.
 * ================================================================ */

static void *k_map_physical(uint64_t physical, uint32_t size)
{
    (void)size;
    return (void *)(uintptr_t)physical;
}

static void k_unmap_physical(void *virtual_addr, uint32_t size)
{
    (void)virtual_addr;
    (void)size;
}


/* ================================================================
 *  Kernel Interface
 * ================================================================ */

static NB_LOCK g_log_lock;

static void nb_lock_init_impl(NB_LOCK *lock)
{
    lock->state = 0;
    lock->owner = 0;
    lock->recursion = 0;
}

static void nb_lock_acquire_impl(NB_LOCK *lock)
{
    while (__sync_lock_test_and_set(&lock->state, 1))
        __asm__ volatile("pause");
}

static void nb_lock_release_impl(NB_LOCK *lock)
{
    __sync_lock_release(&lock->state);
}

static void k_log(uint32_t level, const char *component,
                  const char *source, const char *message)
{
    nb_lock_acquire_impl(&g_log_lock);
    static const char *level_names[] = { "INFO", "WARN", "ERROR" };
    serial_puts("[NLOG ");
    if (level < 3) serial_puts(level_names[level]);
    else serial_putc('0' + level);
    serial_puts("] ");
    serial_puts(component);
    serial_puts("/");
    serial_puts(source);
    serial_puts(": ");
    serial_puts(message);
    serial_puts("\r\n");
    nb_lock_release_impl(&g_log_lock);
}

static uint64_t k_get_time_us(void)
{
    return 0;
}

static void k_acquire_lock(NB_LOCK *lock) { nb_lock_acquire_impl(lock); }
static void k_release_lock(NB_LOCK *lock) { nb_lock_release_impl(lock); }

static NB_KERNEL_IFACE g_kernel_iface;


/* ================================================================
 *  Find heap region from UEFI memory map
 * ================================================================ */

static int find_heap_region(
    void *memory_map, uint64_t map_entries, uint32_t desc_size,
    uint64_t *out_base, uint64_t *out_size)
{
    uint8_t *base = (uint8_t *)memory_map;
    for (uint64_t i = 0; i < map_entries; i++) {
        EFI_MEMORY_DESCRIPTOR *desc =
            (EFI_MEMORY_DESCRIPTOR *)(base + i * desc_size);
        if (desc->Type == EfiConventionalMemory && desc->NumberOfPages >= 256) {
            *out_base = desc->PhysicalStart;
            *out_size = desc->NumberOfPages * 4096;
            return 0;
        }
    }
    return -1;
}


/* ================================================================
 *  ELF64 Symbol Lookup
 * ================================================================ */

typedef NB_STATUS (*nb_driver_entry_fn_t)(NB_DRIVER_OBJECT *, NB_KERNEL_IFACE *);

typedef struct {
    uint64_t symtab;
    uint64_t strtab;
    uint64_t hash;
    uint64_t gnu_hash;
    uint32_t strtab_size;
    uint32_t sym_count;
} elf_dyn_info_t;

static int elf_parse_dynamic(Elf64_Phdr *phdrs, uint16_t phnum,
                             elf_dyn_info_t *info, uint8_t *load_buf, uint64_t base_vaddr)
{
    info->symtab = 0; info->strtab = 0; info->hash = 0;
    info->gnu_hash = 0; info->strtab_size = 0; info->sym_count = 0;

    for (uint16_t i = 0; i < phnum; i++) {
        if (phdrs[i].p_type != PT_DYNAMIC) continue;
        Elf64_Dyn *dyn = (Elf64_Dyn *)(load_buf + (phdrs[i].p_vaddr - base_vaddr));
        uint64_t dyn_entries = phdrs[i].p_filesz / sizeof(Elf64_Dyn);
        for (uint64_t j = 0; j < dyn_entries; j++) {
            switch (dyn[j].d_tag) {
            case DT_NULL: break;
            case DT_SYMTAB: info->symtab = dyn[j].d_un.d_ptr; break;
            case DT_STRTAB: info->strtab = dyn[j].d_un.d_ptr; break;
            case DT_HASH:   info->hash = dyn[j].d_un.d_ptr;   break;
            case DT_GNU_HASH: info->gnu_hash = dyn[j].d_un.d_ptr; break;
            case DT_STRSZ:  info->strtab_size = (uint32_t)dyn[j].d_un.d_val; break;
            default: break;
            }
        }
        if (info->hash) {
            uint32_t *hash_data = (uint32_t *)(load_buf + (info->hash - base_vaddr));
            info->sym_count = hash_data[1];
        }
        return 0;
    }
    return -1;
}

static uint64_t elf_find_symbol(elf_dyn_info_t *info, const char *name)
{
    if (!info->symtab || !info->strtab) return 0;
    Elf64_Sym *syms = (Elf64_Sym *)info->symtab;
    const char *strtab = (const char *)info->strtab;
    uint32_t count = info->sym_count ? info->sym_count : 256;
    for (uint32_t i = 1; i < count; i++) {
        uint32_t name_off = syms[i].st_name;
        if (name_off == 0) continue;
        const char *sym_name = strtab + name_off;
        const char *a = sym_name;
        const char *b = name;
        while (*a && *b && *a == *b) { a++; b++; }
        if (*a == *b) return syms[i].st_value;
    }
    return 0;
}


/* ================================================================
 *  Driver Manager
 *
 *  Tracks all loaded .nbdrv drivers in a simple array.
 *  Each driver has its own driver object allocated by the loader.
 * ================================================================ */

#define MAX_LOADED_DRIVERS 64

typedef struct {
    char                 name[64];
    NB_DRIVER_OBJECT    *driver;
    void                *elf_buffer;
    uint64_t             elf_size;
    NB_STATUS            init_status;
} LOADED_DRIVER;

static LOADED_DRIVER g_loaded_drivers[MAX_LOADED_DRIVERS];
static uint32_t       g_loaded_count = 0;

static void driver_manager_init(void)
{
    g_loaded_count = 0;
    serial_puts("[DRV_MGR] Driver manager initialized\r\n");
}

static LOADED_DRIVER *driver_manager_find(const char *name)
{
    for (uint32_t i = 0; i < g_loaded_count; i++) {
        if (g_loaded_drivers[i].name[0] == '\0') continue;
        const char *a = g_loaded_drivers[i].name;
        const char *b = name;
        int match = 1;
        for (int j = 0; j < 63; j++) {
            if (a[j] != b[j]) { match = 0; break; }
            if (a[j] == '\0') break;
        }
        if (match) return &g_loaded_drivers[i];
    }
    return NULL;
}

static LOADED_DRIVER *driver_manager_alloc(void)
{
    if (g_loaded_count >= MAX_LOADED_DRIVERS) return NULL;
    LOADED_DRIVER *d = &g_loaded_drivers[g_loaded_count++];
    d->name[0] = '\0';
    d->driver = NULL;
    d->elf_buffer = NULL;
    d->elf_size = 0;
    d->init_status = NB_STATUS_ERROR;
    return d;
}


/* ================================================================
 *  I/O Manager
 *
 *  Creates I/O requests and dispatches them to the appropriate
 *  driver's dispatch table. Supports synchronous dispatch.
 * ================================================================ */

typedef struct {
    uint32_t            id;
    NB_IRP_MJ           major_function;
    NB_STATUS           status;
    void               *buffer;
    uint32_t            buffer_length;
    uint32_t            bytes_transferred;
    NB_DEVICE_OBJECT   *device;
    volatile int        completed;
    uint64_t            io_control_code;
    uint64_t            offset;
    uint32_t            minor_function;
} IO_REQUEST;

#define MAX_IO_REQUESTS 128

static IO_REQUEST g_io_requests[MAX_IO_REQUESTS];
static uint32_t    g_io_request_count = 0;
static NB_LOCK     g_io_lock;

static void io_manager_init(void)
{
    g_io_request_count = 0;
    nb_lock_init_impl(&g_io_lock);
    serial_puts("[IO_MGR] I/O manager initialized\r\n");
}

static IO_REQUEST *io_create_request(NB_IRP_MJ major, void *buf, uint32_t buf_len)
{
    nb_lock_acquire_impl(&g_io_lock);
    if (g_io_request_count >= MAX_IO_REQUESTS) {
        nb_lock_release_impl(&g_io_lock);
        return NULL;
    }
    IO_REQUEST *req = &g_io_requests[g_io_request_count++];
    nb_lock_release_impl(&g_io_lock);

    static uint32_t next_id = 1;
    req->id = next_id++;
    req->major_function = major;
    req->status = NB_STATUS_PENDING;
    req->buffer = buf;
    req->buffer_length = buf_len;
    req->bytes_transferred = 0;
    req->device = NULL;
    req->completed = 0;
    req->io_control_code = 0;
    req->offset = 0;
    req->minor_function = 0;
    return req;
}

static NB_STATUS io_dispatch_sync(IO_REQUEST *req, NB_DEVICE_OBJECT *dev)
{
    if (!req || !dev) return NB_STATUS_INVALID_PARAMETER;
    if (!dev->driver) return NB_STATUS_INVALID_PARAMETER;

    NB_DISPATCH_TABLE *dt = &dev->driver->dispatch;
    NB_DISPATCH_ROUTINE handler = NULL;

    switch (req->major_function) {
    case NB_IRP_MJ_CREATE:             handler = dt->create; break;
    case NB_IRP_MJ_CLOSE:              handler = dt->close; break;
    case NB_IRP_MJ_READ:               handler = dt->read; break;
    case NB_IRP_MJ_WRITE:              handler = dt->write; break;
    case NB_IRP_MJ_DEVICE_CONTROL:     handler = dt->device_control; break;
    case NB_IRP_MJ_PNP:                handler = dt->pnp; break;
    case NB_IRP_MJ_POWER:              handler = dt->power; break;
    default: return NB_STATUS_NOT_SUPPORTED;
    }

    if (!handler) return NB_STATUS_NOT_SUPPORTED;

    req->device = dev;
    NB_REQUEST nbreq;
    nbreq.id = req->id;
    nbreq.major_function = req->major_function;
    nbreq.minor_function = req->minor_function;
    nbreq.status = NB_STATUS_PENDING;
    nbreq.buffer = req->buffer;
    nbreq.buffer_length = req->buffer_length;
    nbreq.bytes_transferred = 0;
    nbreq.device_object = dev;
    nbreq.driver_object = dev->driver;
    nbreq.user_context = NULL;
    nbreq.io_control_code = req->io_control_code;
    nbreq.pending = 0;
    nbreq.cancelled = 0;
    nbreq.completed = 0;
    nbreq.offset = req->offset;
    nbreq.timestamp = 0;
    nb_lock_init(&nbreq.lock);

    NB_STATUS status = handler(dev, &nbreq);

    req->status = status;
    req->bytes_transferred = nbreq.bytes_transferred;
    req->completed = 1;

    return status;
}


/* ================================================================
 *  ELF64 Driver Loader
 * ================================================================ */

static int load_and_init_driver(
    void *elf_buffer, uint64_t elf_size, const char *driver_name)
{
    serial_puts("[KERNEL] Loading driver: ");
    serial_puts(driver_name);
    serial_puts("\r\n");

    if (elf_size < sizeof(Elf64_Ehdr)) {
        serial_puts("[KERNEL]   ELF too small\r\n");
        return -1;
    }

    Elf64_Ehdr *ehdr = (Elf64_Ehdr *)elf_buffer;
    if (ehdr->e_ident[0] != 0x7F || ehdr->e_ident[1] != 'E' ||
        ehdr->e_ident[2] != 'L'  || ehdr->e_ident[3] != 'F') {
        serial_puts("[KERNEL]   Bad ELF magic\r\n");
        return -1;
    }
    serial_puts("[KERNEL]   ELF OK, type=");
    serial_puthex32(ehdr->e_type);
    serial_puts("\r\n");
    if (ehdr->e_ident[4] != 2 || ehdr->e_type != 3) {
        serial_puts("[KERNEL]   Not ELF64 shared object\r\n");
        return -1;
    }

    Elf64_Phdr *phdrs = (Elf64_Phdr *)((uint8_t *)elf_buffer + ehdr->e_phoff);
    serial_puts("[KERNEL]   phdrs at ");
    serial_puthex64((uint64_t)phdrs);
    serial_puts(" phnum=");
    serial_puthex32(ehdr->e_phnum);
    serial_puts("\r\n");

    uint64_t base_vaddr = 0;
    for (uint16_t i = 0; i < ehdr->e_phnum; i++) {
        if (phdrs[i].p_type == PT_LOAD) {
            if (base_vaddr == 0 || phdrs[i].p_vaddr < base_vaddr)
                base_vaddr = phdrs[i].p_vaddr;
        }
    }
    serial_puts("[KERNEL]   base_vaddr=");
    serial_puthex64(base_vaddr);
    serial_puts("\r\n");

    uint64_t load_top = 0;
    for (uint16_t i = 0; i < ehdr->e_phnum; i++) {
        if (phdrs[i].p_type == PT_LOAD) {
            uint64_t end = phdrs[i].p_vaddr + phdrs[i].p_memsz;
            if (end > load_top) load_top = end;
        }
    }

    uint64_t load_size = load_top - base_vaddr;
    serial_puts("[KERNEL]   load_size=");
    serial_puthex64(load_size);
    serial_puts("\r\n");
    void *load_buf = kalloc_pool((uint32_t)load_size);
    if (!load_buf) {
        serial_puts("[KERNEL]   Failed to allocate driver memory\r\n");
        return -1;
    }
    serial_puts("[KERNEL]   load_buf=");
    serial_puthex64((uint64_t)load_buf);
    serial_puts("\r\n");

    uint8_t *lb = (uint8_t *)load_buf;
    for (uint64_t i = 0; i < load_size; i++) lb[i] = 0;

    for (uint16_t i = 0; i < ehdr->e_phnum; i++) {
        if (phdrs[i].p_type != PT_LOAD) continue;
        uint64_t vaddr = phdrs[i].p_vaddr - base_vaddr;
        uint8_t *dst = lb + vaddr;
        uint8_t *src = (uint8_t *)elf_buffer + phdrs[i].p_offset;
        for (uint64_t j = 0; j < phdrs[i].p_filesz; j++) dst[j] = src[j];
    }

    /* Patch R_X86_64_RELATIVE relocations via PT_DYNAMIC */
    for (uint16_t i = 0; i < ehdr->e_phnum; i++) {
        if (phdrs[i].p_type != PT_DYNAMIC) continue;
        Elf64_Dyn *dyn = (Elf64_Dyn *)(lb + (phdrs[i].p_vaddr - base_vaddr));
        uint64_t dyn_entries = phdrs[i].p_filesz / sizeof(Elf64_Dyn);
        uint64_t rela_offset = 0, rela_size = 0, rela_ent = 0;
        for (uint64_t j = 0; j < dyn_entries; j++) {
            if (dyn[j].d_tag == DT_RELA)   rela_offset = dyn[j].d_un.d_ptr;
            if (dyn[j].d_tag == DT_RELASZ) rela_size   = dyn[j].d_un.d_val;
            if (dyn[j].d_tag == DT_RELAENT) rela_ent   = dyn[j].d_un.d_val;
        }
        if (rela_offset && rela_size && rela_ent && rela_ent == 24) {
            uint8_t *rela_base = lb + (rela_offset - base_vaddr);
            uint64_t count = rela_size / rela_ent;
            for (uint64_t r = 0; r < count; r++) {
                uint64_t *entry = (uint64_t *)(rela_base + r * rela_ent);
                uint64_t r_offset = entry[0];
                uint64_t r_info   = entry[1];
                uint64_t r_addend = entry[2];
                if ((r_info >> 32) == R_X86_64_RELATIVE) {
                    uint64_t *target = (uint64_t *)(lb + (r_offset - base_vaddr));
                    *target = (uint64_t)lb + (r_addend - base_vaddr);
                }
            }
        }
        break;
    }

    /* Parse .dynamic for symbol table */
    serial_puts("[KERNEL]   Parsing .dynamic...\r\n");
    elf_dyn_info_t dyn_info;
    if (elf_parse_dynamic(phdrs, ehdr->e_phnum, &dyn_info, lb, base_vaddr) != 0) {
        serial_puts("[KERNEL]   No .dynamic section\r\n");
        kfree_pool(load_buf);
        return -1;
    }

    if (dyn_info.symtab) dyn_info.symtab += (uint64_t)load_buf - base_vaddr;
    if (dyn_info.strtab) dyn_info.strtab += (uint64_t)load_buf - base_vaddr;

    /* Resolve PLT/GOT entries */
    {
        uint64_t pltgot = 0, jmprel = 0, pltrelsz = 0, rela_plt_ent = 24;
        for (uint16_t i = 0; i < ehdr->e_phnum; i++) {
            if (phdrs[i].p_type != PT_DYNAMIC) continue;
            Elf64_Dyn *dyn = (Elf64_Dyn *)(lb + (phdrs[i].p_vaddr - base_vaddr));
            uint64_t dyn_entries = phdrs[i].p_filesz / sizeof(Elf64_Dyn);
            for (uint64_t j = 0; j < dyn_entries; j++) {
                if (dyn[j].d_tag == DT_PLTGOT)    pltgot    = dyn[j].d_un.d_ptr;
                if (dyn[j].d_tag == DT_JMPREL)    jmprel    = dyn[j].d_un.d_ptr;
                if (dyn[j].d_tag == DT_PLTRELSZ)  pltrelsz  = dyn[j].d_un.d_val;
                if (dyn[j].d_tag == DT_RELAENT)   rela_plt_ent = dyn[j].d_un.d_val;
            }
            break;
        }

        if (pltgot && jmprel && pltrelsz) {
            uint8_t *got_base = lb + (pltgot - base_vaddr);
            uint8_t *rela_base = lb + (jmprel - base_vaddr);
            uint64_t count = pltrelsz / rela_plt_ent;

            for (uint64_t r = 0; r < count; r++) {
                uint64_t *entry = (uint64_t *)(rela_base + r * rela_plt_ent);
                uint64_t r_offset = entry[0];
                uint64_t r_info   = entry[1];

                uint32_t sym_idx = (uint32_t)(r_info >> 32);
                uint32_t rel_type = (uint32_t)(r_info & 0xFFFFFFFF);
                if (rel_type != 7) continue;

                Elf64_Sym *syms = (Elf64_Sym *)dyn_info.symtab;
                const char *strtab = (const char *)dyn_info.strtab;

                uint64_t addr = 0;
                if (syms[sym_idx].st_value != 0) {
                    addr = (uint64_t)lb + (syms[sym_idx].st_value - base_vaddr);
                } else {
                    const char *sym_name = strtab + syms[sym_idx].st_name;

                    if (k_strcmp(sym_name, "calloc") == 0)
                        addr = (uint64_t)kernel_calloc;
                    else if (k_strcmp(sym_name, "free") == 0)
                        addr = (uint64_t)kfree_pool;
                    else if (k_strcmp(sym_name, "memset") == 0)
                        addr = (uint64_t)k_builtin_memset;
                    else if (k_strcmp(sym_name, "memcpy") == 0)
                        addr = (uint64_t)k_builtin_memcpy;
                    else if (k_strcmp(sym_name, "strlen") == 0)
                        addr = (uint64_t)k_builtin_strlen;
                    else if (k_strcmp(sym_name, "strncpy") == 0)
                        addr = (uint64_t)k_strncpy;
                    else if (k_strcmp(sym_name, "strcmp") == 0)
                        addr = (uint64_t)k_strcmp;
                    else if (k_strcmp(sym_name, "__stack_chk_fail") == 0)
                        addr = (uint64_t)__stack_chk_fail;
                }

                if (addr) {
                    uint64_t *got_entry = (uint64_t *)(lb + (r_offset - base_vaddr));
                    *got_entry = addr;
                } else {
                    const char *sym_name = strtab + syms[sym_idx].st_name;
                    serial_puts("[KERNEL]   WARN: unresolved: ");
                    serial_puts(sym_name);
                    serial_puts("\r\n");
                }
            }
        }
    }

    serial_puts("[KERNEL]   PLT resolved, finding entry...\r\n");

    /* Find nb_driver_entry */
    uint64_t entry_offset = elf_find_symbol(&dyn_info, "nb_driver_entry");
    if (entry_offset == 0) {
        serial_puts("[KERNEL]   nb_driver_entry not found\r\n");
        kfree_pool(load_buf);
        return -1;
    }

    serial_puts("[KERNEL]   entry_offset=");
    serial_puthex64(entry_offset);
    serial_puts("\r\n");

    serial_puts("[KERNEL]   lb=");
    serial_puthex64((uint64_t)lb);
    serial_puts(" base_vaddr=");
    serial_puthex64(base_vaddr);
    serial_puts("\r\n");

    nb_driver_entry_fn_t entry_fn =
        (nb_driver_entry_fn_t)(lb + (entry_offset - base_vaddr));

    serial_puts("[KERNEL]   entry_fn=");
    serial_puthex64((uint64_t)entry_fn);
    serial_puts("\r\n");

    /* Allocate driver object */
    serial_puts("[KERNEL]   allocating drv obj, size=");
    serial_putdec(sizeof(NB_DRIVER_OBJECT));
    serial_puts("\r\n");
    NB_DRIVER_OBJECT *drv = (NB_DRIVER_OBJECT *)kalloc_zero_pool(sizeof(NB_DRIVER_OBJECT));
    serial_puts("[KERNEL]   drv=");
    serial_puthex64((uint64_t)drv);
    serial_puts("\r\n");
    if (!drv) {
        serial_puts("[KERNEL]   drv alloc FAILED\r\n");
        kfree_pool(load_buf);
        return -1;
    }

    serial_puts("[KERNEL]   copying name...\r\n");
    const char *src = driver_name;
    char *dst = drv->name;
    for (int i = 0; i < 63 && *src; i++) *dst++ = *src++;
    *dst = '\0';
    serial_puts("[KERNEL]   name copied OK\r\n");

    /* Register with driver manager */
    serial_puts("[KERNEL]   driver_manager_alloc...\r\n");
    LOADED_DRIVER *ld = driver_manager_alloc();
    serial_puts("[KERNEL]   ld=");
    serial_puthex64((uint64_t)ld);
    serial_puts("\r\n");
    if (ld) {
        const char *n = driver_name;
        char *d2 = ld->name;
        for (int i = 0; i < 63 && *n; i++) *d2++ = *n++;
        *d2 = '\0';
        ld->driver = drv;
        ld->elf_buffer = load_buf;
        ld->elf_size = load_size;
    }

    /* Call nb_driver_entry */
    serial_puts("[KERNEL]   Calling entry_fn at ");
    serial_puthex64((uint64_t)entry_fn);
    serial_puts(" drv=");
    serial_puthex64((uint64_t)drv);
    serial_puts(" iface=");
    serial_puthex64((uint64_t)&g_kernel_iface);
    serial_puts("\r\n");
    NB_STATUS status = entry_fn(drv, &g_kernel_iface);

    if (ld) ld->init_status = status;

    if (status == NB_STATUS_SUCCESS) {
        serial_puts("[KERNEL]   Driver loaded OK: ");
        serial_puts(driver_name);
        serial_puts("\r\n");
    } else {
        serial_puts("[KERNEL]   Driver init failed: ");
        serial_puts(driver_name);
        serial_puts(" status=");
        serial_putdec(status);
        serial_puts("\r\n");
    }

    return 0;
}





/* ================================================================
 *  Kernel Entry Point
 * ================================================================ */

void nkrn_main(NKRN_BOOT_CONTEXT *Context)
{
    serial_puts("\r\n========================================\r\n");
    serial_puts("[KERNEL] Nebulon Kernel v0.2.0\r\n");
    serial_puts("[KERNEL] nkrn entered\r\n");
    serial_puts("[KERNEL] STEP 0: entry OK\r\n");

    /* Initialize IDT */
    serial_puts("[KERNEL] STEP 1: installing IDT...\r\n");
    idt_install();
    serial_puts("[KERNEL] STEP 1: IDT installed\r\n");

    /* Initialize kernel lock */
    serial_puts("[KERNEL] STEP 2: init lock...\r\n");
    nb_lock_init_impl(&g_log_lock);
    serial_puts("[KERNEL] STEP 2: lock OK\r\n");

    /* Initialize driver manager */
    serial_puts("[KERNEL] STEP 3: driver_manager_init...\r\n");
    driver_manager_init();
    serial_puts("[KERNEL] STEP 3: driver_manager OK\r\n");

    /* Initialize I/O manager */
    serial_puts("[KERNEL] STEP 4: io_manager_init...\r\n");
    io_manager_init();
    serial_puts("[KERNEL] STEP 4: io_manager OK\r\n");

    /* Set up kernel interface for drivers */
    serial_puts("[KERNEL] STEP 5: setting iface fields...\r\n");
    g_kernel_iface.log              = k_log;
    serial_puts("[KERNEL] STEP 5a: log\r\n");
    g_kernel_iface.alloc_pool       = kalloc_pool;
    serial_puts("[KERNEL] STEP 5b: alloc_pool\r\n");
    g_kernel_iface.alloc_zero_pool  = kalloc_zero_pool;
    serial_puts("[KERNEL] STEP 5c: alloc_zero_pool\r\n");
    g_kernel_iface.free_pool        = kfree_pool;
    serial_puts("[KERNEL] STEP 5d: free_pool\r\n");
    g_kernel_iface.acquire_lock     = k_acquire_lock;
    serial_puts("[KERNEL] STEP 5e: acquire_lock\r\n");
    g_kernel_iface.release_lock     = k_release_lock;
    serial_puts("[KERNEL] STEP 5f: release_lock\r\n");
    g_kernel_iface.create_timer     = NULL;
    g_kernel_iface.start_timer      = NULL;
    g_kernel_iface.stop_timer       = NULL;
    g_kernel_iface.destroy_timer    = NULL;
    g_kernel_iface.queue_work_item  = NULL;
    g_kernel_iface.cancel_work_item = NULL;
    g_kernel_iface.map_dma          = NULL;
    g_kernel_iface.unmap_dma        = NULL;
    g_kernel_iface.connect_interrupt   = NULL;
    g_kernel_iface.disconnect_interrupt = NULL;
    g_kernel_iface.get_time_us        = k_get_time_us;
    serial_puts("[KERNEL] STEP 5g: get_time_us\r\n");
    g_kernel_iface.iface_size         = sizeof(NB_KERNEL_IFACE);
    serial_puts("[KERNEL] STEP 5h: iface_size=");
    serial_putdec(sizeof(NB_KERNEL_IFACE));
    serial_puts("\r\n");
    g_kernel_iface.read_sectors       = k_read_sectors;
    serial_puts("[KERNEL] STEP 5i: read_sectors\r\n");
    g_kernel_iface.write_sectors      = k_write_sectors;
    serial_puts("[KERNEL] STEP 5j: write_sectors\r\n");
    g_kernel_iface.sector_size        = 512;
    g_kernel_iface.partition_lba      = 2099200;
    g_kernel_iface.mmio_write32       = k_mmio_write32;
    g_kernel_iface.mmio_read32        = k_mmio_read32;
    g_kernel_iface.mmio_write64       = k_mmio_write64;
    g_kernel_iface.mmio_read64        = k_mmio_read64;
    g_kernel_iface.mmio_write8        = k_mmio_write8;
    g_kernel_iface.mmio_read8         = k_mmio_read8;
    g_kernel_iface.io_write8          = k_io_write8;
    g_kernel_iface.io_read8           = k_io_read8;
    g_kernel_iface.io_write32         = k_io_write32;
    g_kernel_iface.io_read32          = k_io_read32;
    g_kernel_iface.map_physical       = k_map_physical;
    g_kernel_iface.unmap_physical     = k_unmap_physical;

    serial_puts("[KERNEL] STEP 5: iface OK\r\n");

    /* Display boot info */
    serial_puts("[KERNEL] STEP 6: boot info...\r\n");
    serial_puts("[KERNEL] Context ptr: ");
    serial_puthex64((uint64_t)Context);
    serial_puts("\r\n");
    serial_puts("[KERNEL] memory_map_entries: ");
    serial_putdec(Context->memory_map_entries);
    serial_puts("\r\n");
    serial_puts("[KERNEL] framebuffer: ");
    serial_puthex64(Context->framebuffer_address);
    serial_puts("\r\n");
    serial_puts("[KERNEL] nxfs_nbdrv_addr: ");
    serial_puthex64(Context->nxfs_nbdrv_address);
    serial_puts("\r\n");
    serial_puts("[KERNEL] nxfs_nbdrv_size: ");
    serial_puthex64(Context->nxfs_nbdrv_size);
    serial_puts("\r\n");
    serial_puts("[KERNEL] driver_list_addr: ");
    serial_puthex64(Context->driver_list_address);
    serial_puts("\r\n");
    serial_puts("[KERNEL] driver_list_count: ");
    serial_puthex64(Context->driver_list_count);
    serial_puts("\r\n");

    /* Initialize heap */
    serial_puts("[KERNEL] STEP 7: heap...\r\n");
    {
        uint64_t heap_phys = 0, heap_sz = 0;
        int hr = find_heap_region(Context->memory_map, Context->memory_map_entries,
                             48, &heap_phys, &heap_sz);
        serial_puts("[KERNEL] STEP 7a: find_heap returned ");
        serial_putdec(hr);
        serial_puts("\r\n");
        if (hr == 0)
        {
            serial_puts("[KERNEL] heap_phys: ");
            serial_puthex64(heap_phys);
            serial_puts(" size: ");
            serial_putdec(heap_sz);
            serial_puts("\r\n");
            if (heap_sz > 16 * 1024 * 1024) heap_sz = 16 * 1024 * 1024;
            heap_init(heap_phys, heap_sz);
            serial_puts("[KERNEL] STEP 7b: heap_init OK\r\n");
        } else {
            serial_puts("[KERNEL] STEP 7: ERROR no heap region!\r\n");
        }
    }

    /* Initialize IDE block I/O */
    serial_puts("[KERNEL] STEP 8: ide_init...\r\n");
    ide_init();
    serial_puts("[KERNEL] STEP 8: ide_init OK\r\n");

    /* Enumerate PCI devices */
    serial_puts("[KERNEL] STEP 9: pci_enumerate...\r\n");
    pci_enumerate();
    serial_puts("[KERNEL] STEP 9: pci_enumerate OK\r\n");

    /* Load drivers from boot context */
    serial_puts("[KERNEL] STEP 10: loading drivers...\r\n");

    /* Load nxfs.nbdrv from boot context (legacy path) */
    serial_puts("[KERNEL] STEP 10a: nxfs check addr=");
    serial_puthex64(Context->nxfs_nbdrv_address);
    serial_puts(" size=");
    serial_puthex64(Context->nxfs_nbdrv_size);
    serial_puts("\r\n");
    if (Context->nxfs_nbdrv_address != 0 && Context->nxfs_nbdrv_size != 0) {
        serial_puts("[KERNEL] STEP 10b: loading nxfs...\r\n");
        load_and_init_driver(
            (void *)(uintptr_t)Context->nxfs_nbdrv_address,
            Context->nxfs_nbdrv_size, "nxfs");
        serial_puts("[KERNEL] STEP 10b: nxfs loaded\r\n");
    }

    /* Load additional drivers from driver list */
    serial_puts("[KERNEL] STEP 10c: driver_list check\r\n");
    if (Context->driver_list_address != 0 && Context->driver_list_count > 0) {
        typedef struct {
            uint64_t address;
            uint64_t size;
            char     name[56];
        } DRIVER_ENTRY;

        DRIVER_ENTRY *entries = (DRIVER_ENTRY *)(uintptr_t)Context->driver_list_address;
        serial_puts("[KERNEL] STEP 10d: loading ");
        serial_putdec(Context->driver_list_count);
        serial_puts(" drivers\r\n");
        serial_puts("[KERNEL] entries ptr: ");
        serial_puthex64((uint64_t)entries);
        serial_puts("\r\n");
        for (uint64_t i = 0; i < Context->driver_list_count; i++) {
            serial_puts("[KERNEL]   entry[");
            serial_putdec(i);
            serial_puts("] addr=");
            serial_puthex64(entries[i].address);
            serial_puts(" size=");
            serial_puthex64(entries[i].size);
            serial_puts(" name=");
            serial_puts(entries[i].name);
            serial_puts("\r\n");
            if (entries[i].address != 0 && entries[i].size != 0) {
                serial_puts("[KERNEL]   driver ");
                serial_putdec(i);
                serial_puts(": ");
                serial_puts(entries[i].name);
                serial_puts("\r\n");
                load_and_init_driver(
                    (void *)(uintptr_t)entries[i].address,
                    entries[i].size, entries[i].name);
            }
        }
    } else {
        serial_puts("[KERNEL] STEP 10c: no driver list\r\n");
    }

    /* Report loaded drivers */
    serial_puts("[KERNEL] STEP 11: report...\r\n");
    serial_puts("[KERNEL] Loaded drivers: ");
    serial_putdec(g_loaded_count);
    serial_puts("\r\n");
    for (uint32_t i = 0; i < g_loaded_count; i++) {
        serial_puts("  ");
        serial_puts(g_loaded_drivers[i].name);
        serial_puts(": ");
        if (g_loaded_drivers[i].init_status == NB_STATUS_SUCCESS)
            serial_puts("OK");
        else
            serial_puts("FAILED");
        serial_puts("\r\n");
    }

    serial_puts("[KERNEL] INIT COMPLETE\r\n");
    serial_puts("========================================\r\n");

    for (;;) __asm__ volatile("hlt");
}
