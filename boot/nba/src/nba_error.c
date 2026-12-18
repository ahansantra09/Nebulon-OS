/*
 * nba_error.c - NBA Error Code Strings
 *
 * Nebulon Engineering Standard - Phase 2.0
 */

#include "../include/nba.h"

const char *
nba_error_string(NBA_ERROR_CODE code)
{
    switch(code)
    {
        case NBA_SUCCESS:                 return "Success";
        case NBA_ERROR_INVALID_PARAMETER: return "Invalid parameter";
        case NBA_ERROR_OUT_OF_MEMORY:     return "Out of memory";
        case NBA_ERROR_FILE_NOT_FOUND:    return "File not found";
        case NBA_ERROR_FILE_READ_FAILED:  return "File read failed";
        case NBA_ERROR_FILE_WRITE_FAILED: return "File write failed";
        case NBA_ERROR_INVALID_MAGIC:     return "Invalid magic number";
        case NBA_ERROR_INVALID_VERSION:   return "Invalid format version";
        case NBA_ERROR_INVALID_DIMENSIONS:return "Invalid dimensions";
        case NBA_ERROR_INVALID_OFFSET:    return "Invalid file offset";
        case NBA_ERROR_INVALID_RECT:      return "Invalid rectangle";
        case NBA_ERROR_INTEGER_OVERFLOW:  return "Integer overflow";
        case NBA_ERROR_DATA_TRUNCATED:    return "Data truncated";
        case NBA_ERROR_BUFFER_TOO_SMALL:  return "Buffer too small";
        case NBA_ERROR_COMPRESSION_FAILED:return "Compression failed";
        case NBA_ERROR_DECOMPRESSION_FAILED: return "Decompression failed";
        case NBA_ERROR_INVALID_FRAME_TYPE:return "Invalid frame type";
        case NBA_ERROR_TOO_MANY_RECTS:    return "Too many rectangles";
        case NBA_ERROR_SIZE_MISMATCH:     return "Header total_size does not match image length";
        default:                          return "Unknown error";
    }
}
