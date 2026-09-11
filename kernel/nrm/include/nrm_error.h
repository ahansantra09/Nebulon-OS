/*
 * ============================================================
 * NRM (Nebulon Relocatable Module) Format - Error Codes
 *
 * Specification: NRM v1.0
 * ============================================================
 */

#ifndef NRM_ERROR_H
#define NRM_ERROR_H

/*
 * NRM error codes
 */
typedef enum {
    NRM_SUCCESS                     = 0,

    /* Parameter errors */
    NRM_ERROR_INVALID_PARAMETER     = 1,
    NRM_ERROR_INVALID_MAGIC         = 2,
    NRM_ERROR_UNSUPPORTED_VERSION   = 3,

    /* Structural errors */
    NRM_ERROR_CORRUPTED             = 4,
    NRM_ERROR_INVALID_HEADER        = 5,
    NRM_ERROR_INVALID_SECTION       = 6,
    NRM_ERROR_INVALID_RELOCATION    = 7,
    NRM_ERROR_INVALID_EXPORT        = 8,
    NRM_ERROR_INVALID_IMPORT        = 9,

    /* Relocation errors */
    NRM_ERROR_RELOCATION_FAILED     = 10,
    NRM_ERROR_IMPORT_NOT_FOUND      = 11,
    NRM_ERROR_CIRCULAR_DEPENDENCY   = 12,

    /* Memory errors */
    NRM_ERROR_OUT_OF_MEMORY         = 13,
    NRM_ERROR_BUFFER_TOO_SMALL      = 14,

    /* Load errors */
    NRM_ERROR_UNSUPPORTED_FORMAT    = 15,
    NRM_ERROR_LOAD_FAILED           = 16,
    NRM_ERROR_ALREADY_LOADED        = 17,
    NRM_ERROR_NOT_LOADED            = 18,

    /* Verification errors */
    NRM_ERROR_CHECKSUM              = 19,
    NRM_ERROR_SIGNATURE             = 20,

    /* Builder errors */
    NRM_ERROR_BUILD                 = 21,
    NRM_ERROR_COMPILER              = 22,
    NRM_ERROR_LINKER                = 23,

    /* Dependency errors */
    NRM_ERROR_DEPENDENCY_NOT_FOUND  = 24,
    NRM_ERROR_DEPENDENCY_FAILED     = 25,

    /* Internal */
    NRM_ERROR_INTERNAL              = 26
} NRM_ERROR_CODE;

/*
 * Get human-readable string for an error code
 */
const char *nrm_error_string(NRM_ERROR_CODE code);

#endif /* NRM_ERROR_H */
