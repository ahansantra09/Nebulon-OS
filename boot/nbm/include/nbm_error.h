#ifndef NEBULON_NBM_ERROR_H
#define NEBULON_NBM_ERROR_H

/*
 * ============================================================
 * Nebulon Boot Module
 *
 * Error Definitions
 *
 * File:
 * nbm_error.h
 *
 * Specification:
 * NBM v1.0
 * ============================================================
 */

typedef enum
{

    /*
     * Success
     */
    NBM_SUCCESS = 0,



    /*
     * Invalid parameter.
     */
    NBM_ERROR_INVALID_PARAMETER,



    /*
     * Invalid magic.
     */
    NBM_ERROR_INVALID_MAGIC,



    /*
     * Unsupported version.
     */
    NBM_ERROR_UNSUPPORTED_VERSION,



    /*
     * Corrupted file.
     */
    NBM_ERROR_CORRUPTED,



    /*
     * Invalid header.
     */
    NBM_ERROR_INVALID_HEADER,



    /*
     * Invalid section.
     */
    NBM_ERROR_INVALID_SECTION,



    /*
     * Invalid relocation.
     */
    NBM_ERROR_INVALID_RELOCATION,



    /*
     * Relocation failed.
     */
    NBM_ERROR_RELOCATION_FAILED,



    /*
     * Invalid entry point.
     */
    NBM_ERROR_INVALID_ENTRY,

	NBM_ERROR_INVALID_ENTRY_POINT,
	
    /*
     * Memory allocation failed.
     */
    NBM_ERROR_OUT_OF_MEMORY,



    /*
     * Buffer too small.
     */
    NBM_ERROR_BUFFER_TOO_SMALL,



    /*
     * File format not supported.
     */
    NBM_ERROR_UNSUPPORTED_FORMAT,



    /*
     * Loader failed.
     */
    NBM_ERROR_LOAD_FAILED,



    /*
     * Checksum mismatch.
     */
    NBM_ERROR_CHECKSUM,



    /*
     * Signature verification failed.
     */
    NBM_ERROR_SIGNATURE,



    /*
     * Builder failed.
     */
    NBM_ERROR_BUILD,



    /*
     * Compiler failed.
     */
    NBM_ERROR_COMPILER,



    /*
     * Linker failed.
     */
    NBM_ERROR_LINKER,



    /*
     * Internal error.
     */
    NBM_ERROR_INTERNAL,

	NBM_ERROR_IMPORT_NOT_FOUND
	
} NBM_ERROR_CODE;

#endif
