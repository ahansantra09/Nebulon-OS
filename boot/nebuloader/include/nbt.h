#ifndef NEBULOADER_NBT_H
#define NEBULOADER_NBT_H

#include <efi.h>
#include <efilib.h>

#include "../../nbt/include/nbt.h"

EFI_STATUS
NbtOpenFromFile(
    EFI_FILE_PROTOCOL *File,
    NBT_HANDLE *Handle,
    VOID **Buffer
);

#endif
