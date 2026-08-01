#ifndef NEBULON_NBM_CONTEXT_H
#define NEBULON_NBM_CONTEXT_H

/*
 * ============================================================
 * Nebulon Boot Module
 *
 * Runtime Context
 *
 * File:
 * nbm_context.h
 *
 * Passed to every NBM module.
 *
 * Specification:
 * NBM v1.0
 * ============================================================
 */

#include <efi.h>
#include <efilib.h>

/*
 * ------------------------------------------------------------
 * Runtime Context
 * ------------------------------------------------------------
 *
 * This is the only parameter passed to
 * nbm_main().
 *
 * ExitBootServices() is performed by the
 * NBM module itself when it is ready.
 *
 */

typedef struct
{

    /*
     * Original UEFI image handle.
     */
    EFI_HANDLE ImageHandle;



    /*
     * Original EFI System Table.
     */
    EFI_SYSTEM_TABLE *SystemTable;

} NBM_CONTEXT;


/*
 * ------------------------------------------------------------
 * NBM Entry Point
 * ------------------------------------------------------------
 *
 * Every executable NBM exports exactly one
 * entry point with this prototype.
 *
 */

typedef
EFI_STATUS
(*NBM_ENTRY_POINT)
(
    NBM_CONTEXT *Context
);

#endif
