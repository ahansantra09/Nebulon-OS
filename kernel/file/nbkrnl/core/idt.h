/*
 * ============================================================
 * Nebulon Kernel
 *
 * File:
 * idt.h
 *
 * Purpose:
 * Minimal IDT setup for post-ExitBootServices execution.
 * Prevents triple-faults when NMIs or other interrupts fire.
 * ============================================================
 */

#ifndef NEBULON_IDT_H
#define NEBULON_IDT_H

#include <stdint.h>

#pragma pack(1)

typedef struct {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
} IDT_ENTRY;

typedef struct {
    uint16_t limit;
    uint64_t base;
} IDT_POINTER;

#pragma pack()

#define IDT_ENTRIES 256

static IDT_ENTRY idt[IDT_ENTRIES];
static IDT_POINTER idt_ptr;

static void idt_set_entry(int vector, uint64_t handler)
{
    idt[vector].offset_low  = (uint16_t)(handler & 0xFFFF);
    idt[vector].offset_mid  = (uint16_t)((handler >> 16) & 0xFFFF);
    idt[vector].offset_high = (uint32_t)((handler >> 32) & 0xFFFFFFFF);
    idt[vector].selector    = 0x08;
    idt[vector].ist         = 0;
    idt[vector].type_attr   = 0x8E;
    idt[vector].reserved    = 0;
}

static void idt_install(void)
{
    extern void idt_handler_stub_no_err(void);
    extern void idt_handler_stub_err(void);

    uint64_t stub_no_err, stub_err;
    __asm__ volatile("lea idt_handler_stub_no_err(%%rip), %0" : "=r"(stub_no_err));
    __asm__ volatile("lea idt_handler_stub_err(%%rip), %0" : "=r"(stub_err));

    for (int i = 0; i < IDT_ENTRIES; i++) {
        /* All vectors use the no_err stub for simplicity;
           both stubs just cli+hlt forever */
        idt_set_entry(i, stub_no_err);
    }

    idt_ptr.limit = sizeof(idt) - 1;
    idt_ptr.base  = (uint64_t)&idt;

    __asm__ volatile(
        "lidt %0"
        :
        : "m"(idt_ptr)
        : "memory"
    );
}

#endif
