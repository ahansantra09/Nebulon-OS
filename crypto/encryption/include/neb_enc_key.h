/*
 * Legacy NBEN shared-key salt definition.
 * DEPRECATED: the active boot path does not read a shared key from NV index
 * 0x01800001 and does not consume this header. Current artifacts use NBDE v1:
 * a per-artifact NBKM key file wrapped to the device TPM RSA identity at
 * persistent handle 0x81010002; its public-key ID is protected at NV index
 * 0x01800007 under PCR 7 policy. Retained only for development compatibility.
 * Do not use this constant or the legacy shared-key route for releases.
 */
#ifndef NEB_ENC_KEY_H
#define NEB_ENC_KEY_H
#include <stdint.h>
static const uint8_t neb_enc_salt[32] = {
 0xc7,0xc4,0xa1,0x53,0x61,0x2f,0xa1,0x6a,0x4e,0xa1,0x14,0xc3,0x21,0xb0,0x95,0x38,
 0x65,0x74,0xb1,0x8f,0x62,0x9e,0xd5,0x1d,0x21,0x99,0x85,0xe5,0x90,0xd0,0x94,0xbd
};
#endif
