#include "nbi.h"
#include <stdio.h>
#include <string.h>
static int checks,failures;
#define T(x) do{checks++;if(!(x)){failures++;printf("FAIL line %d: %s\n",__LINE__,#x);}}while(0)
int main(void){
 uint8_t b[NBI_HEADER_SIZE+16]; NBI_HEADER*h=(NBI_HEADER*)b; const char*r=NULL;
 memset(b,0,sizeof b);h->magic=NBI_MAGIC;h->version_major=1;h->width=2;h->height=2;h->pixel_format=NBI_PIXFMT_BGRA8888;h->stride=8;h->data_offset=40;h->data_size=16;h->total_size=56;
 T(nbi_validate(b,sizeof b,&r)==NBI_SUCCESS);
 T(nbi_validate(b,39,&r)==NBI_ERR_TRUNCATED);
 h->magic=0;T(nbi_validate(b,sizeof b,&r)==NBI_ERR_MAGIC);h->magic=NBI_MAGIC;
 h->width=0;T(nbi_validate(b,sizeof b,&r)==NBI_ERR_DIMENSIONS);h->width=2;
 h->pixel_format=99;T(nbi_validate(b,sizeof b,&r)==NBI_ERR_FORMAT);h->pixel_format=NBI_PIXFMT_BGRA8888;
 h->stride=7;T(nbi_validate(b,sizeof b,&r)==NBI_ERR_OVERFLOW);h->stride=8;
 h->total_size=55;T(nbi_validate(b,sizeof b,&r)==NBI_ERR_SIZE);
 printf("NBI tests: %d checks, %d failures\n",checks,failures);return failures?1:0;
}
