#include "nbs.h"
#include <stdio.h>
#include <string.h>
static int checks,failures;
#define T(x) do{checks++;if(!(x)){failures++;printf("FAIL line %d: %s\n",__LINE__,#x);}}while(0)
int main(void){
 uint8_t b[NBS_HEADER_SIZE+8];NBS_HEADER*h=(NBS_HEADER*)b;const char*r=0;
 memset(b,0,sizeof b);h->magic=NBS_MAGIC;h->version_major=1;h->codec=NBS_CODEC_PCM_S16LE;h->channels=2;h->sample_rate=48000;h->bits_per_sample=16;h->block_align=4;h->byte_rate=192000;h->data_offset=40;h->data_size=8;h->total_size=48;
 T(nbs_validate(b,sizeof b,&r)==NBS_SUCCESS);
 T(nbs_validate(b,39,&r)==NBS_ERR_TRUNCATED);
 h->magic=0;T(nbs_validate(b,sizeof b,&r)==NBS_ERR_MAGIC);h->magic=NBS_MAGIC;
 h->channels=3;T(nbs_validate(b,sizeof b,&r)==NBS_ERR_CHANNELS);h->channels=2;
 h->sample_rate=1000;T(nbs_validate(b,sizeof b,&r)==NBS_ERR_RATE);h->sample_rate=48000;
 h->block_align=2;T(nbs_validate(b,sizeof b,&r)==NBS_ERR_ALIGNMENT);h->block_align=4;
 h->data_size=7;T(nbs_validate(b,sizeof b,&r)==NBS_ERR_SIZE);
 printf("NBS tests: %d checks, %d failures\n",checks,failures);return failures?1:0;
}
