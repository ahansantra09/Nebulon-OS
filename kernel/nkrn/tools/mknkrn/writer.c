/*
 * ============================================================
 * Nebulon Kernel Builder
 *
 * File:
 * writer.c
 *
 * Purpose:
 * Write NKRN output file.
 *
 * ============================================================
 */

#include "internal.h"
#include "memory.h"

#define NKRN_PREFERRED_BASE    0x100000


MKNKRN_ERROR
mknkrn_write_output(
    MKNKRN_CONTEXT *Context
)
{
    FILE *file;

    if(Context == NULL)
    {
        return MKNKRN_ERROR_INVALID_PARAMETER;
    }

    if(Context->image.buffer == NULL)
    {
        return MKNKRN_ERROR_INVALID_PARAMETER;
    }

    /*
     * Fill header
     */
    NKRN_HEADER *header = (NKRN_HEADER *)Context->image.buffer;

    header->magic = NKRN_MAGIC;
    header->version_major = NKRN_VERSION_MAJOR;
    header->version_minor = NKRN_VERSION_MINOR;
    header->architecture = NKRN_ARCH_X86_64;
    header->module_type = NKRN_MODULE_KERNEL;
    header->flags = 0;
    header->image_size = Context->image.size;
    header->entry_point = Context->image.entry_offset ?
                          Context->image.entry_offset :
                          Context->image.section_offset;
    header->preferred_base = NKRN_PREFERRED_BASE;
    header->section_count = Context->image.section_count;
    header->relocation_count = Context->elf.relocation_count;
    header->section_table_offset = Context->image.section_table_offset;
    header->relocation_table_offset = Context->image.relocation_offset;
    header->import_table_offset = 0;
    header->export_table_offset = 0;
    header->import_count = 0;
    header->export_count = 0;
    header->checksum = 0;

    memset(&header->module_id, 0, sizeof(NKRN_UUID));
    memset(header->reserved, 0, sizeof(header->reserved));

    /*
     * Write file
     */
    file = fopen(Context->output_file, "wb");
    if(file == NULL)
    {
        return MKNKRN_ERROR_FILE_WRITE;
    }

    if(fwrite(Context->image.buffer, 1, Context->image.size, file) !=
       Context->image.size)
    {
        fclose(file);
        return MKNKRN_ERROR_FILE_WRITE;
    }

    fclose(file);

    return MKNKRN_SUCCESS;
}
