/*
 * encrypt.h - EFS Encryption (STEP 3.14)
 */

#ifndef NXFS_ENCRYPT_H
#define NXFS_ENCRYPT_H

#include "nxfs_types.h"
#include "nxfs.h"

nxfs_status_t nxfs_encrypt_data(nxfs_volume_t *vol, nxfs_inode_t inode,
                                  void *data, uint32_t size, uint32_t buf_capacity);
nxfs_status_t nxfs_decrypt_data(nxfs_volume_t *vol, nxfs_inode_t inode,
                                  void *data, uint32_t size);
nxfs_bool_t nxfs_is_encrypted(mft_record_header_t *record);

#endif /* NXFS_ENCRYPT_H */
