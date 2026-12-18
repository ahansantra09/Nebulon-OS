#include "nbi.h"
#include <string.h>
#include <stdint.h>
const char *nbi_error_string(NBI_ERROR e) {
    static const char *const names[]={"success","invalid parameter","truncated NBI header or payload","invalid NBI1 magic","unsupported NBI version","invalid image dimensions","unsupported pixel format or compression","invalid data offset","file size mismatch","integer overflow or invalid stride","reserved fields must be zero"};
    return (unsigned)e < sizeof(names)/sizeof(names[0]) ? names[e] : "unknown NBI error";
}
NBI_ERROR nbi_validate(const uint8_t *d,size_t n,const char **why) {
    const NBI_HEADER *h; uint64_t row, payload;
    if(why) *why=NULL;
    if(!d) { if(why)*why="null input"; return NBI_ERR_PARAMETER; }
    if(n<NBI_HEADER_SIZE) { if(why)*why="file shorter than 40-byte header"; return NBI_ERR_TRUNCATED; }
    h=(const NBI_HEADER *)d;
    if(h->magic!=NBI_MAGIC) { if(why)*why="expected NBI1 magic"; return NBI_ERR_MAGIC; }
    if(h->version_major!=NBI_VERSION_MAJOR || h->version_minor>NBI_VERSION_MINOR) { if(why)*why="unsupported NBI version"; return NBI_ERR_VERSION; }
    if(!h->width || !h->height || h->width>NBI_MAX_WIDTH || h->height>NBI_MAX_HEIGHT) { if(why)*why="dimensions outside 1..16384"; return NBI_ERR_DIMENSIONS; }
    if((h->pixel_format!=NBI_PIXFMT_BGRA8888 && h->pixel_format!=NBI_PIXFMT_RGBA8888) || h->compression!=NBI_COMP_NONE) { if(why)*why="v1 supports uncompressed BGRA8888/RGBA8888 only"; return NBI_ERR_FORMAT; }
    if(h->flags || h->reserved) { if(why)*why="nonzero reserved field"; return NBI_ERR_RESERVED; }
    row=(uint64_t)h->width*4u; payload=row*h->height;
    if(row>UINT32_MAX || payload>UINT32_MAX || h->stride!=row) { if(why)*why="stride or image byte count overflow/mismatch"; return NBI_ERR_OVERFLOW; }
    if(h->data_offset<NBI_HEADER_SIZE || h->data_offset>n) { if(why)*why="pixel data offset outside file"; return NBI_ERR_OFFSET; }
    if(h->data_size!=payload || (uint64_t)h->data_offset+h->data_size!=n || h->total_size!=n) { if(why)*why="data_size/total_size does not exactly match pixel payload"; return NBI_ERR_SIZE; }
    return NBI_SUCCESS;
}
