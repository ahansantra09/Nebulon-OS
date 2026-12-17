#ifndef NEBULOADER_NBM_H
#define NEBULOADER_NBM_H

/*
==============================================================
Nebuloader

File:
nbm.h

Purpose:
UEFI wrapper around the Nebulon Boot Module library.

This header exposes only the high-level loader functions used
by Nebuloader.

All NBM parsing, validation, relocation and execution are
implemented inside libnbm.a.

==============================================================
*/

#include <efi.h>
#include <efilib.h>

/*
 * Public NBM library headers
 */
#include "../../nbm/include/nbm.h"


/*
==============================================================
Load an NBM module

Opens the exact absolute EFI path supplied by the NBT entry, allocates executable pages,
copies the image into memory and invokes:

    nbm_open()
    nbm_load()

==============================================================
*/

EFI_STATUS
NbmLoadModule(
    EFI_FILE_PROTOCOL *Root,
    CHAR8 *AbsolutePath,
    NBM_HANDLE *Handle
);



/*
==============================================================
Execute loaded module

Calls:

    nbm_execute()

==============================================================
*/

EFI_STATUS
NbmExecuteModule(
    NBM_HANDLE *Handle,
    NBM_CONTEXT *Context
);



/*
==============================================================
Unload module

Calls:

    nbm_close()

and releases allocated UEFI pages.

==============================================================
*/

EFI_STATUS
NbmUnloadModule(
    NBM_HANDLE *Handle
);

#endif
