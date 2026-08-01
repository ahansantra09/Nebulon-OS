/*
 * ============================================================
 * Nebulon Kernel
 *
 * File:
 * kernel.c
 *
 * Purpose:
 * Core kernel entry point.
 *
 * Specification:
 * NKRN v1.0
 * ============================================================
 */

#include "../../nkrn/include/nkrn.h"


void
nkrn_main(
    NKRN_BOOT_CONTEXT *Context
)
{
    (void)Context;

    for(;;)
    {
        __asm__ volatile("hlt");
    }
}
