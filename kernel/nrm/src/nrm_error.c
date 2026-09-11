/*
 * nrm_error_string.c - Get human-readable error string
 */

#include "nrm.h"

const char *nrm_error_string(NRM_ERROR_CODE code)
{
    switch (code) {
        case NRM_SUCCESS:                    return "Success";
        case NRM_ERROR_INVALID_PARAMETER:    return "Invalid parameter";
        case NRM_ERROR_INVALID_MAGIC:        return "Invalid magic number";
        case NRM_ERROR_UNSUPPORTED_VERSION:  return "Unsupported version";
        case NRM_ERROR_CORRUPTED:            return "Corrupted data";
        case NRM_ERROR_INVALID_HEADER:       return "Invalid header";
        case NRM_ERROR_INVALID_SECTION:      return "Invalid section";
        case NRM_ERROR_INVALID_RELOCATION:   return "Invalid relocation";
        case NRM_ERROR_INVALID_EXPORT:       return "Invalid export";
        case NRM_ERROR_INVALID_IMPORT:       return "Invalid import";
        case NRM_ERROR_RELOCATION_FAILED:    return "Relocation failed";
        case NRM_ERROR_IMPORT_NOT_FOUND:     return "Import symbol not found";
        case NRM_ERROR_CIRCULAR_DEPENDENCY:  return "Circular dependency detected";
        case NRM_ERROR_OUT_OF_MEMORY:        return "Out of memory";
        case NRM_ERROR_BUFFER_TOO_SMALL:     return "Buffer too small";
        case NRM_ERROR_UNSUPPORTED_FORMAT:   return "Unsupported format";
        case NRM_ERROR_LOAD_FAILED:          return "Load failed";
        case NRM_ERROR_ALREADY_LOADED:       return "Already loaded";
        case NRM_ERROR_NOT_LOADED:           return "Not loaded";
        case NRM_ERROR_CHECKSUM:             return "Checksum mismatch";
        case NRM_ERROR_SIGNATURE:            return "Signature verification failed";
        case NRM_ERROR_BUILD:                return "Build failure";
        case NRM_ERROR_COMPILER:             return "Compiler failure";
        case NRM_ERROR_LINKER:               return "Linker failure";
        case NRM_ERROR_DEPENDENCY_NOT_FOUND: return "Dependency not found";
        case NRM_ERROR_DEPENDENCY_FAILED:    return "Dependency load failed";
        case NRM_ERROR_INTERNAL:             return "Internal error";
        default:                             return "Unknown error";
    }
}
