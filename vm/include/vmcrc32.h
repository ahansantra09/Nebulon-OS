#ifndef VMCRC32_H
#define VMCRC32_H

#include <stdint.h>
#include <stddef.h>

uint32_t vm_crc32(const void *data, size_t len);

#endif
