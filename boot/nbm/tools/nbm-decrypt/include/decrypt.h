/*
 * decrypt.h - decryption operations for nbm-decrypt.
 */

#ifndef NBMDECRYPT_DECRYPT_H
#define NBMDECRYPT_DECRYPT_H

#include "cli.h"

/*
 * Decrypt mode: open the master key, then either decrypt one
 * *.nbm.enc or sweep a directory.  Returns 0 on success.
 */
int
nbmdecrypt_run(const NBMDECRYPT_ARGS *args);

#endif /* NBMDECRYPT_DECRYPT_H */
