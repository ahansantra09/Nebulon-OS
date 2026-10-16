/*
 * encrypt.h - encryption operations for nbm-encrypt.
 */

#ifndef NBMENCRYPT_ENCRYPT_H
#define NBMENCRYPT_ENCRYPT_H

#include "cli.h"

/*
 * Encrypt mode: open the master key, then either encrypt one .nbm or
 * sweep a directory.  Returns 0 on success.
 */
int
nbmencrypt_run(const NBMENCRYPT_ARGS *args);

#endif /* NBMENCRYPT_ENCRYPT_H */
