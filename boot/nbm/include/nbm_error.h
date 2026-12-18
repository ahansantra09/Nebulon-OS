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
 * NBM v2.3.1.2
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


/*
 * Human-readable name for an error code.
 *
 * `static inline` so it is usable from both the EFI runtime and
 * host tooling without pulling in another translation unit, and
 * so a caller can report *why* a fail-closed security check
 * refused a module instead of an opaque numeric code.
 */
static inline const char *
nbm_error_string(
    NBM_ERROR_CODE Code
)
{
    switch(Code)
    {
        case NBM_SUCCESS:                  return "success";
        case NBM_ERROR_INVALID_PARAMETER:  return "invalid parameter";
        case NBM_ERROR_INVALID_MAGIC:      return "invalid magic";
        case NBM_ERROR_UNSUPPORTED_VERSION:return "unsupported version";
        case NBM_ERROR_CORRUPTED:          return "corrupted image";
        case NBM_ERROR_INVALID_HEADER:     return "invalid header";
        case NBM_ERROR_INVALID_SECTION:    return "invalid section";
        case NBM_ERROR_INVALID_RELOCATION: return "invalid relocation";
        case NBM_ERROR_RELOCATION_FAILED:  return "relocation failed";
        case NBM_ERROR_INVALID_ENTRY:      return "invalid entry point";
        case NBM_ERROR_INVALID_ENTRY_POINT:return "invalid entry point";
        case NBM_ERROR_OUT_OF_MEMORY:      return "out of memory";
        case NBM_ERROR_BUFFER_TOO_SMALL:   return "buffer too small";
        case NBM_ERROR_UNSUPPORTED_FORMAT: return "unsupported format";
        case NBM_ERROR_LOAD_FAILED:        return "load failed";
        case NBM_ERROR_CHECKSUM:           return "checksum mismatch";
        case NBM_ERROR_SIGNATURE:          return "signature verification failed";
        case NBM_ERROR_BUILD:              return "build failed";
        case NBM_ERROR_COMPILER:           return "compiler failed";
        case NBM_ERROR_LINKER:             return "linker failed";
        case NBM_ERROR_INTERNAL:           return "internal error";
        case NBM_ERROR_IMPORT_NOT_FOUND:   return "import not found";
        default:                           return "unknown error";
    }
}

#endif
