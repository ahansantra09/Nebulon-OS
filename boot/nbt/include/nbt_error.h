#ifndef NEBULON_NBT_ERROR_H
#define NEBULON_NBT_ERROR_H


/*
 * Nebulon Boot Table
 *
 * Error Definitions
 *
 * Specification:
 * Phase 1.58 Boot Architecture
 *
 * Internal Version:
 * 1.0
 */



typedef enum
{

    /*
     * Operation completed successfully
     */
    NBT_SUCCESS = 0,



    /*
     * Invalid function parameter
     */
    NBT_ERROR_INVALID_PARAMETER = 1,



    /*
     * Memory operation failed
     */
    NBT_ERROR_MEMORY_FAILURE = 2,



    /*
     * Invalid NBT magic value
     */
    NBT_ERROR_INVALID_MAGIC = 3,



    /*
     * Unsupported file version
     */
    NBT_ERROR_UNSUPPORTED_VERSION = 4,



    /*
     * Invalid header structure
     */
    NBT_ERROR_INVALID_HEADER = 5,



    /*
     * Entry table is invalid
     */
    NBT_ERROR_INVALID_ENTRY_TABLE = 6,



    /*
     * Requested entry not found
     */
    NBT_ERROR_ENTRY_NOT_FOUND = 7,



    /*
     * Invalid boot entry
     */
    NBT_ERROR_INVALID_ENTRY = 8,



    /*
     * Invalid filesystem path
     */
    NBT_ERROR_INVALID_PATH = 9,



    /*
     * Signature verification failed
     */
    NBT_ERROR_SIGNATURE_FAILURE = 10,



    /*
     * Security policy rejected operation
     */
    NBT_ERROR_SECURITY_POLICY = 11,



    /*
     * Provided buffer is too small
     */
    NBT_ERROR_BUFFER_TOO_SMALL = 12,



    /*
     * Feature is not implemented
     */
    NBT_ERROR_UNSUPPORTED = 13,



    /*
     * Data corruption detected
     */
    NBT_ERROR_CORRUPTED = 14,



    /*
     * Internal subsystem error
     */
    NBT_ERROR_INTERNAL = 15,



    /*
     * Index outside valid range
     */
    NBT_ERROR_INDEX_OUT_OF_RANGE = 16,



    /*
     * NBT table is read-only
     */
    NBT_ERROR_READ_ONLY = 17,



    /*
     * Entry already exists
     */
    NBT_ERROR_ALREADY_EXISTS = 18,



    /*
     * Invalid boot priority value
     */
    NBT_ERROR_INVALID_PRIORITY = 19



} NBT_ERROR_CODE;



#endif
