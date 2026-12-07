#ifndef NEB_NBDE_HOST_H
#define NEB_NBDE_HOST_H

#include <stdint.h>
#include "nbde.h"

/* Host-only RSA-OAEP key wrapping and atomic NBDE file packaging. */
int neb_nbde_host_build_file(const char *payload_nben,
                             const char *nbkm_keyfile,
                             const char *device_public_key,
                             const char *output_nbde,
                             uint16_t expected_artifact_type);

#endif
