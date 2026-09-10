/*
 * ncfg_error.h - Nebulon Configuration Error Codes
 *
 * Nebulon Engineering Standard - Phase 1.60
 */

#ifndef NEBULON_NCFG_ERROR_H
#define NEBULON_NCFG_ERROR_H

typedef enum NCFG_ERROR_CODE
{
    NCFG_SUCCESS                    = 0,
    NCFG_ERROR_INVALID_PARAMETER    = 1,
    NCFG_ERROR_OUT_OF_MEMORY        = 2,
    NCFG_ERROR_BUFFER_TOO_SMALL     = 3,
    NCFG_ERROR_FILE_NOT_FOUND       = 4,
    NCFG_ERROR_FILE_READ_FAILED     = 5,
    NCFG_ERROR_FILE_WRITE_FAILED    = 6,
    NCFG_ERROR_INVALID_MAGIC        = 7,
    NCFG_ERROR_INVALID_VERSION      = 8,
    NCFG_ERROR_INVALID_CHECKSUM     = 9,
    NCFG_ERROR_TABLE_FULL           = 10,
    NCFG_ERROR_NOT_FOUND            = 11,
    NCFG_ERROR_ALREADY_EXISTS       = 12,
    NCFG_ERROR_INVALID_FORMAT       = 13,
    NCFG_ERROR_SECTION_FULL         = 14,
    NCFG_ERROR_KEY_TOO_LONG         = 15,
    NCFG_ERROR_VALUE_TOO_LONG       = 16,
    NCFG_ERROR_STRING_TABLE_FULL    = 17,
    NCFG_ERROR_READ_ONLY            = 18,
    NCFG_ERROR_INVALID_KEY          = 19,
    NCFG_ERROR_INVALID_VALUE        = 20

} NCFG_ERROR_CODE;

#endif /* NEBULON_NCFG_ERROR_H */
