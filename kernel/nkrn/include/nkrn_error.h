#ifndef NEBULON_NKRN_ERROR_H
#define NEBULON_NKRN_ERROR_H

/*
 * ============================================================
 * Nebulon Kernel Binary
 *
 * Error Definitions
 *
 * File:
 * nkrn_error.h
 *
 * Specification:
 * NKRN v1.0
 * ============================================================
 */

typedef enum
{

    /*
     * Success
     */
    NKRN_SUCCESS = 0,



    /*
     * Invalid parameter.
     */
    NKRN_ERROR_INVALID_PARAMETER,



    /*
     * Invalid magic.
     */
    NKRN_ERROR_INVALID_MAGIC,



    /*
     * Unsupported version.
     */
    NKRN_ERROR_UNSUPPORTED_VERSION,



    /*
     * Corrupted file.
     */
    NKRN_ERROR_CORRUPTED,



    /*
     * Invalid header.
     */
    NKRN_ERROR_INVALID_HEADER,



    /*
     * Invalid section.
     */
    NKRN_ERROR_INVALID_SECTION,



    /*
     * Invalid relocation.
     */
    NKRN_ERROR_INVALID_RELOCATION,



    /*
     * Relocation failed.
     */
    NKRN_ERROR_RELOCATION_FAILED,



    /*
     * Invalid entry point.
     */
    NKRN_ERROR_INVALID_ENTRY,

    NKRN_ERROR_INVALID_ENTRY_POINT,
	
    /*
     * Memory allocation failed.
     */
    NKRN_ERROR_OUT_OF_MEMORY,



    /*
     * Buffer too small.
     */
    NKRN_ERROR_BUFFER_TOO_SMALL,



    /*
     * File format not supported.
     */
    NKRN_ERROR_UNSUPPORTED_FORMAT,



    /*
     * Loader failed.
     */
    NKRN_ERROR_LOAD_FAILED,



    /*
     * Checksum mismatch.
     */
    NKRN_ERROR_CHECKSUM,



    /*
     * Signature verification failed.
     */
    NKRN_ERROR_SIGNATURE,



    /*
     * Builder failed.
     */
    NKRN_ERROR_BUILD,



    /*
     * Compiler failed.
     */
    NKRN_ERROR_COMPILER,



    /*
     * Linker failed.
     */
    NKRN_ERROR_LINKER,



    /*
     * Internal error.
     */
    NKRN_ERROR_INTERNAL,

    NKRN_ERROR_IMPORT_NOT_FOUND
	
} NKRN_ERROR_CODE;
#endif
