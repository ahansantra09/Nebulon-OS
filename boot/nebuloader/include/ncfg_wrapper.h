#ifndef NEBULOADER_NCFG_H
#define NEBULOADER_NCFG_H

#include <efi.h>
#include <efilib.h>

#include "../../ncfg/include/ncfg_loader.h"


/*
 * NCFG operations for nebuloader
 */


/*
 * Read NCFG file from EFI filesystem
 */
EFI_STATUS
NcfgReadFromFile(
    EFI_FILE_PROTOCOL *Root,
    const uint8_t *guid,
    void **out_buffer,
    uint32_t *out_size
);


/*
 * Set fail count in NCFG buffer (modify in-place)
 * Caller provides the raw NCFG buffer and size.
 * The buffer is modified and written back to the file.
 */
EFI_STATUS
NcfgSetFailCount(
    EFI_FILE_PROTOCOL *Root,
    const uint8_t *guid,
    void *ncfg_buf,
    uint32_t ncfg_size,
    uint32_t fail_count
);


/*
 * Convert GUID bytes to EFI path:
 * \EFI\NEBULON\Configuration\{GUID}.ncfg
 * out must be at least 128 CHAR16.
 */
void
NcfgGuidToPath(
    const uint8_t *guid,
    CHAR16 *out
);


#endif /* NEBULOADER_NCFG_H */
