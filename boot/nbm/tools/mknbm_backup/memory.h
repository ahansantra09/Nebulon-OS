#ifndef MKNBM_MEMORY_H
#define MKNBM_MEMORY_H

#include <stddef.h>


void *nbm_malloc(
    size_t size,
    const char *file,
    int line
);


void nbm_free(
    void *ptr
);


void nbm_memory_report(void);


#define NBM_MALLOC(x) \
    nbm_malloc(x,__FILE__,__LINE__)


#define NBM_FREE(x) \
    nbm_free(x)


#endif
