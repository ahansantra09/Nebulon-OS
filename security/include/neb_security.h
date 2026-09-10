/*
 * neb_security.h - Nebulon Security Module Umbrella Header
 *
 * Single include for all security primitives.
 * All code is HOST-SIDE ONLY (runs on development machine).
 *
 * Nebulon Security Module v2.0
 */

#ifndef NEB_SECURITY_H
#define NEB_SECURITY_H

/* Generic signing/verification API */
#include "neb_sign.h"

/* Trusted key table with revocation */
#include "neb_key_table.h"

/* AEAD encryption (host-side, OpenSSL) */
#include "neb_aead.h"

/* TPM 2.0 interface (host-side) */
#include "neb_tpm.h"

#endif /* NEB_SECURITY_H */
