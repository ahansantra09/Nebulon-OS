#ifndef NEBULOADER_NBA_H
#define NEBULOADER_NBA_H

#include <efi.h>
#include <efilib.h>

#include "nba.h"

/*
 * NBA Display Module v2.0
 *
 * Loads .nba v2 files (dirty rectangle + RLE format),
 * decodes frames without PNG dependency,
 * and renders to the UEFI GOP framebuffer.
 *
 * NbaDisplayEmbedded() plays from data embedded directly in the
 * .efi binary (zero disk I/O, instant playback).
 */

EFI_STATUS
NbaDisplayShow(
    EFI_FILE_PROTOCOL *Root
);

EFI_STATUS
NbaDisplayEmbedded(void);

#endif /* NEBULOADER_NBA_H */
