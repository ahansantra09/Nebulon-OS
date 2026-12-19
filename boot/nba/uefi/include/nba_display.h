#ifndef NEBULON_NBA_DISPLAY_H
#define NEBULON_NBA_DISPLAY_H

#include <efi.h>

/* Plays the authenticated, embedded NBA animation through UEFI GOP. */
EFI_STATUS NbaDisplayFromFile(EFI_HANDLE ImageHandle);

#endif
