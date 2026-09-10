/*
 * usn.c - USN Change Journal (STEP 3.13)
 */

#include "nxfs/usn.h"
#include "nxfs/checksum.h"
#include <string.h>
#include <stdlib.h>

nxfs_status_t nxfs_usn_open(nxfs_usn_handle_t *usn, void *data, uint32_t size)
{
    if (!usn || !data || size < sizeof(nxfs_usn_header_t))
        return NXFS_ERR_INVAL;

    memset(usn, 0, sizeof(nxfs_usn_handle_t));
    usn->buffer = data;
    usn->buffer_size = size;

    usn->header = (nxfs_usn_header_t *)data;

    if (usn->header->magic != USN_MAGIC) {
        memset(usn->header, 0, sizeof(nxfs_usn_header_t));
        usn->header->magic = USN_MAGIC;
        usn->header->version = 1;
        usn->header->next_usn = 1;
        usn->header->record_count = 0;
        usn->header->max_records = (size - sizeof(nxfs_usn_header_t)) / 256;
    }

    usn->next_usn = usn->header->next_usn;
    return NXFS_OK;
}

nxfs_status_t nxfs_usn_close(nxfs_usn_handle_t *usn)
{
    if (!usn) return NXFS_ERR_INVAL;
    usn->header->next_usn = usn->next_usn;
    usn->buffer = NULL;
    usn->header = NULL;
    return NXFS_OK;
}

nxfs_status_t nxfs_usn_record_change(nxfs_usn_handle_t *usn, nxfs_inode_t file_ref,
                                      nxfs_inode_t parent_ref, uint32_t reason,
                                      const wchar_t *file_name, uint32_t name_len)
{
    if (!usn || !usn->header)
        return NXFS_ERR_INVAL;

    if (usn->header->record_count >= usn->header->max_records)
        return NXFS_ERR_NOSPACE;

    /* Find space for new record */
    uint32_t offset = sizeof(nxfs_usn_header_t);
    uint8_t *base = (uint8_t *)usn->buffer;

    /* Scan to end of existing records */
    for (uint32_t i = 0; i < usn->header->record_count; i++) {
        nxfs_usn_record_t *rec = (nxfs_usn_record_t *)(base + offset);
        if (rec->record_length == 0)
            break;
        offset += rec->record_length;
    }

    uint32_t record_size = sizeof(nxfs_usn_record_t) + name_len * sizeof(wchar_t);
    record_size = (record_size + 7) & ~7; /* Align to 8 bytes */

    if (offset + record_size > usn->buffer_size)
        return NXFS_ERR_NOSPACE;

    nxfs_usn_record_t *rec = (nxfs_usn_record_t *)(base + offset);
    rec->record_length = record_size;
    rec->major_version = 2;
    rec->minor_version = 0;
    rec->file_ref = file_ref;
    rec->parent_ref = parent_ref;
    rec->usn = usn->next_usn++;
    rec->timestamp = 0; /* Would be current time */
    rec->reason = reason;
    rec->source_info = 0;
    rec->file_attributes = 0;
    rec->file_name_length = name_len;

    if (file_name && name_len > 0)
        memcpy(rec->file_name, file_name, name_len * sizeof(wchar_t));

    usn->header->record_count++;
    return NXFS_OK;
}

nxfs_status_t nxfs_usn_read_record(nxfs_usn_handle_t *usn, nxfs_usn_record_t **record,
                                    uint32_t *offset_inout)
{
    if (!usn || !record || !usn->header)
        return NXFS_ERR_INVAL;

    if (!offset_inout)
        return NXFS_ERR_INVAL;

    if (*offset_inout == 0)
        *offset_inout = sizeof(nxfs_usn_header_t);

    uint8_t *base = (uint8_t *)usn->buffer;

    if (*offset_inout >= usn->buffer_size) {
        *record = NULL;
        return NXFS_ERR_NOTFOUND;
    }

    nxfs_usn_record_t *rec = (nxfs_usn_record_t *)(base + *offset_inout);

    if (rec->record_length == 0) {
        *record = NULL;
        return NXFS_ERR_NOTFOUND;
    }

    *record = rec;
    *offset_inout += rec->record_length;
    return NXFS_OK;
}

void nxfs_usn_reset(nxfs_usn_handle_t *usn)
{
    if (!usn || !usn->header)
        return;

    usn->header->record_count = 0;
    usn->header->next_usn = 1;
    usn->next_usn = 1;
}
