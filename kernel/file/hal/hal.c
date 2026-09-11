/*
 * ============================================================
 * Nebulon HAL (Hardware Abstraction Layer)
 *
 * File:
 * hal.c
 *
 * Purpose:
 * Provides hardware abstraction functions similar to
 * Windows hal.dll. This module is loaded as an NRM
 * (Nebulon Relocatable Module) at runtime.
 *
 * Functions:
 * - Port I/O (8/16/32-bit read/write)
 * - Interrupt handling (PIC/APIC)
 * - Timer functions
 * - Memory-mapped I/O
 * - DMA buffer allocation
 * - Cache management
 * - System control (shutdown/reset)
 * - PCI configuration space access
 *
 * Specification: NRM v1.0
 * ============================================================
 */

#include <stdint.h>

/* ============================================================
 * Port I/O Functions
 * ============================================================
 */

/*
 * Read a byte from an I/O port.
 */
uint8_t hal_inb(uint16_t port)
{
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

/*
 * Write a byte to an I/O port.
 */
void hal_outb(uint16_t port, uint8_t val)
{
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

/*
 * Read a word (16-bit) from an I/O port.
 */
uint16_t hal_inw(uint16_t port)
{
    uint16_t val;
    __asm__ volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

/*
 * Write a word (16-bit) to an I/O port.
 */
void hal_outw(uint16_t port, uint16_t val)
{
    __asm__ volatile("outw %0, %1" : : "a"(val), "Nd"(port));
}

/*
 * Read a dword (32-bit) from an I/O port.
 */
uint32_t hal_inl(uint16_t port)
{
    uint32_t val;
    __asm__ volatile("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

/*
 * Write a dword (32-bit) to an I/O port.
 */
void hal_outl(uint16_t port, uint32_t val)
{
    __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port));
}

/*
 * Read a sequence of bytes from a port (string I/O).
 */
void hal_insb(uint16_t port, void *buffer, uint32_t count)
{
    __asm__ volatile(
        "rep insb"
        : "+D"(buffer), "+c"(count)
        : "d"(port)
        : "memory"
    );
}

/*
 * Write a sequence of bytes to a port (string I/O).
 */
void hal_outsb(uint16_t port, const void *buffer, uint32_t count)
{
    __asm__ volatile(
        "rep outsb"
        : "+S"(buffer), "+c"(count)
        : "d"(port)
        : "memory"
    );
}


/* ============================================================
 * Interrupt Handling (8259 PIC)
 * ============================================================
 */

#define PIC1_CMD    0x20
#define PIC1_DATA   0x21
#define PIC2_CMD    0xA0
#define PIC2_DATA   0xA1

/*
 * Send End-Of-Interrupt to the PIC.
 */
void hal_eoi(uint8_t irq)
{
    if (irq >= 8) {
        hal_outb(PIC2_CMD, 0x20);
    }
    hal_outb(PIC1_CMD, 0x20);
}

/*
 * Mask (disable) a specific IRQ line.
 */
void hal_mask_irq(uint8_t irq)
{
    uint16_t port;
    uint8_t val;

    if (irq < 8) {
        port = PIC1_DATA;
        val = hal_inb(port) | (1 << irq);
    } else {
        port = PIC2_DATA;
        val = hal_inb(port) | (1 << (irq - 8));
    }

    hal_outb(port, val);
}

/*
 * Unmask (enable) a specific IRQ line.
 */
void hal_unmask_irq(uint8_t irq)
{
    uint16_t port;
    uint8_t val;

    if (irq < 8) {
        port = PIC1_DATA;
        val = hal_inb(port) & ~(1 << irq);
    } else {
        port = PIC2_DATA;
        val = hal_inb(port) & ~(1 << (irq - 8));
    }

    hal_outb(port, val);
}

/*
 * Disable all IRQs by masking all lines on both PICs.
 */
void hal_disable_all_irqs(void)
{
    hal_outb(PIC1_DATA, 0xFF);
    hal_outb(PIC2_DATA, 0xFF);
}

/*
 * Initialize the 8259 PIC with custom vector offsets.
 */
void hal_init_pic(uint8_t offset1, uint8_t offset2)
{
    /* ICW1: begin initialization */
    hal_outb(PIC1_CMD, 0x11);
    hal_outb(PIC2_CMD, 0x11);

    /* ICW2: vector offsets */
    hal_outb(PIC1_DATA, offset1);
    hal_outb(PIC2_DATA, offset2);

    /* ICW3: cascading */
    hal_outb(PIC1_DATA, 0x04);  /* PIC1 has slave at IRQ2 */
    hal_outb(PIC2_DATA, 0x02);  /* slave cascaded at IRQ2 */

    /* ICW4: 8086 mode */
    hal_outb(PIC1_DATA, 0x01);
    hal_outb(PIC2_DATA, 0x01);

    /* Mask all IRQs initially */
    hal_outb(PIC1_DATA, 0xFF);
    hal_outb(PIC2_DATA, 0xFF);
}


/* ============================================================
 * Timer Functions (8254 PIT)
 * ============================================================
 */

#define PIT_CHANNEL0    0x40
#define PIT_COMMAND     0x43
#define PIT_FREQ        1193182

/*
 * Set the PIT frequency (in Hz).
 */
void hal_set_pit_frequency(uint32_t freq)
{
    uint32_t divisor = PIT_FREQ / freq;
    hal_outb(PIT_COMMAND, 0x36);  /* Channel 0, lobyte/hibyte, rate generator */
    hal_outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFF));
    hal_outb(PIT_CHANNEL0, (uint8_t)((divisor >> 8) & 0xFF));
}

/*
 * Read the current PIT counter value.
 */
uint16_t hal_read_pit_counter(void)
{
    hal_outb(PIT_COMMAND, 0x00);  /* Read-back counter 0 */
    uint16_t low = hal_inb(PIT_CHANNEL0);
    uint16_t high = hal_inb(PIT_CHANNEL0);
    return (high << 8) | low;
}

/*
 * Simple delay using PIT (busy-wait).
 */
void hal_delay(uint32_t milliseconds)
{
    /* ~1000 Hz for approximate millisecond delay */
    hal_set_pit_frequency(1000);

    for (uint32_t i = 0; i < milliseconds; i++) {
        while (hal_read_pit_counter() > 0)
            ;
    }
}


/* ============================================================
 * CPU Information
 * ============================================================
 */

typedef struct {
    uint32_t eax, ebx, ecx, edx;
} cpuid_result_t;

/*
 * Execute CPUID instruction.
 */
cpuid_result_t hal_cpuid(uint32_t leaf)
{
    cpuid_result_t result;
    __asm__ volatile(
        "cpuid"
        : "=a"(result.eax), "=b"(result.ebx),
          "=c"(result.ecx), "=d"(result.edx)
        : "a"(leaf)
    );
    return result;
}

/*
 * Read the CPU timestamp counter (RDTSC).
 */
uint64_t hal_rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}


/* ============================================================
 * Memory-Mapped I/O
 * ============================================================
 */

/*
 * Read a byte from a memory-mapped I/O address.
 */
uint8_t hal_mmio_read8(void *addr)
{
    return *(volatile uint8_t *)addr;
}

/*
 * Read a word from a memory-mapped I/O address.
 */
uint16_t hal_mmio_read16(void *addr)
{
    return *(volatile uint16_t *)addr;
}

/*
 * Read a dword from a memory-mapped I/O address.
 */
uint32_t hal_mmio_read32(void *addr)
{
    return *(volatile uint32_t *)addr;
}

/*
 * Write a byte to a memory-mapped I/O address.
 */
void hal_mmio_write8(void *addr, uint8_t val)
{
    *(volatile uint8_t *)addr = val;
}

/*
 * Write a word to a memory-mapped I/O address.
 */
void hal_mmio_write16(void *addr, uint16_t val)
{
    *(volatile uint16_t *)addr = val;
}

/*
 * Write a dword to a memory-mapped I/O address.
 */
void hal_mmio_write32(void *addr, uint32_t val)
{
    *(volatile uint32_t *)addr = val;
}


/* ============================================================
 * PCI Configuration Space Access
 * ============================================================
 */

#define PCI_CONFIG_ADDR     0xCF8
#define PCI_CONFIG_DATA     0xCFC

/*
 * Build PCI configuration address.
 */
static uint32_t pci_make_address(uint8_t bus, uint8_t device,
                                  uint8_t function, uint8_t offset)
{
    return (1 << 31)                     |
           ((uint32_t)bus << 16)         |
           ((uint32_t)device << 11)      |
           ((uint32_t)function << 8)     |
           (offset & 0xFC);
}

/*
 * Read a dword from PCI configuration space.
 */
uint32_t hal_pci_read32(uint8_t bus, uint8_t device,
                         uint8_t function, uint8_t offset)
{
    hal_outl(PCI_CONFIG_ADDR, pci_make_address(bus, device, function, offset));
    return hal_inl(PCI_CONFIG_DATA);
}

/*
 * Read a word from PCI configuration space.
 */
uint16_t hal_pci_read16(uint8_t bus, uint8_t device,
                         uint8_t function, uint8_t offset)
{
    uint32_t addr = pci_make_address(bus, device, function, offset);
    hal_outl(PCI_CONFIG_ADDR, addr);
    uint32_t data = hal_inl(PCI_CONFIG_DATA);
    return (uint16_t)((data >> ((offset & 2) * 8)) & 0xFFFF);
}

/*
 * Read a byte from PCI configuration space.
 */
uint8_t hal_pci_read8(uint8_t bus, uint8_t device,
                       uint8_t function, uint8_t offset)
{
    uint32_t addr = pci_make_address(bus, device, function, offset);
    hal_outl(PCI_CONFIG_ADDR, addr);
    uint32_t data = hal_inl(PCI_CONFIG_DATA);
    return (uint8_t)((data >> ((offset & 3) * 8)) & 0xFF);
}

/*
 * Write a dword to PCI configuration space.
 */
void hal_pci_write32(uint8_t bus, uint8_t device,
                      uint8_t function, uint8_t offset, uint32_t val)
{
    hal_outl(PCI_CONFIG_ADDR, pci_make_address(bus, device, function, offset));
    hal_outl(PCI_CONFIG_DATA, val);
}

/*
 * Write a word to PCI configuration space.
 */
void hal_pci_write16(uint8_t bus, uint8_t device,
                      uint8_t function, uint8_t offset, uint16_t val)
{
    uint32_t addr = pci_make_address(bus, device, function, offset);
    hal_outl(PCI_CONFIG_ADDR, addr);
    uint32_t data = hal_inl(PCI_CONFIG_DATA);
    uint32_t shift = (offset & 2) * 8;
    data = (data & ~(0xFFFF << shift)) | ((uint32_t)val << shift);
    hal_outl(PCI_CONFIG_DATA, data);
}

/*
 * Write a byte to PCI configuration space.
 */
void hal_pci_write8(uint8_t bus, uint8_t device,
                     uint8_t function, uint8_t offset, uint8_t val)
{
    uint32_t addr = pci_make_address(bus, device, function, offset);
    hal_outl(PCI_CONFIG_ADDR, addr);
    uint32_t data = hal_inl(PCI_CONFIG_DATA);
    uint32_t shift = (offset & 3) * 8;
    data = (data & ~(0xFF << shift)) | ((uint32_t)val << shift);
    hal_outl(PCI_CONFIG_DATA, data);
}

/*
 * Scan PCI bus for devices and return vendor ID.
 * Returns 0xFFFF if no device found at the given address.
 */
uint16_t hal_pci_detect(uint8_t bus, uint8_t device, uint8_t function)
{
    return hal_pci_read16(bus, device, function, 0x00);  /* Vendor ID */
}


/* ============================================================
 * DMA Buffer Helpers
 * ============================================================
 */

/*
 * Invalidate data cache for a memory range.
 * (x86 doesn't need this — caches are coherent, but provided
 *  for API compatibility with architectures that don't.)
 */
void hal_invalidate_cache(void *addr, uint32_t size)
{
    (void)addr;
    (void)size;
    /* x86 caches are coherent; no-op */
}

/*
 * Flush (write-back) data cache for a memory range.
 */
void hal_flush_cache(void *addr, uint32_t size)
{
    (void)addr;
    (void)size;
    /* x86 caches are coherent; no-op */
}


/* ============================================================
 * System Control
 * ============================================================
 */

/*
 * Halt the CPU until the next interrupt.
 */
void hal_halt(void)
{
    __asm__ volatile("sti; hlt");
}

/*
 * Disable interrupts and halt permanently.
 */
void hal_cli_halt(void)
{
    __asm__ volatile("cli; hlt");
}

/*
 * Trigger a system reset via the keyboard controller.
 */
void hal_reset(void)
{
    uint8_t good = 0x02;
    while (good & 0x02)
        good = hal_inb(0x64);
    hal_outb(0x64, 0xFE);
    hal_cli_halt();  /* fallback */
}

/*
 * Shutdown the system (ACPI power off).
 */
void hal_shutdown(void)
{
    /* Try ACPI shutdown via QEMU Bochs/SeaBIOS */
    hal_outw(0x604, 0x2000);

    /* Fallback: keyboard controller reset */
    hal_reset();
}

/*
 * Spin-wait for a number of iterations.
 * Useful for short delays where PIT is overkill.
 */
void hal_spin(uint32_t iterations)
{
    for (volatile uint32_t i = 0; i < iterations; i++) {
        __asm__ volatile("nop");
    }
}


/* ============================================================
 * Module Init / Fini
 * ============================================================
 */

/*
 * Module initialization.
 * Called when the HAL NRM module is loaded.
 */
int __attribute__((used)) nrm_module_init(void)
{
    /* Initialize PIC with vector offsets 0x20 and 0x28 */
    hal_init_pic(0x20, 0x28);

    return 0;  /* success */
}

/*
 * Module finalization.
 * Called when the HAL NRM module is unloaded.
 */
void __attribute__((used)) nrm_module_fini(void)
{
    /* Nothing to clean up */
}
