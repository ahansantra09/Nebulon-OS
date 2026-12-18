#include "nbs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
static int number(const char*s,uint32_t*out){char*e;unsigned long v;if(!s||!*s)return 0;v=strtoul(s,&e,10);if(*e||v>UINT32_MAX)return 0;*out=(uint32_t)v;return 1;}
static uint8_t*read_file(const char*p,size_t*n){FILE*f=fopen(p,"rb");long z;uint8_t*b;if(!f)return NULL;if(fseek(f,0,SEEK_END)||(z=ftell(f))<0||fseek(f,0,SEEK_SET)){fclose(f);return NULL;}b=(uint8_t*)malloc((size_t)z);if(!b){fclose(f);return NULL;}if(fread(b,1,(size_t)z,f)!=(size_t)z){free(b);fclose(f);return NULL;}fclose(f);*n=(size_t)z;return b;}
static int build(int argc,char**argv){
 uint32_t rate,ch,align,bytes;size_t n;uint8_t*raw;NBS_HEADER head;FILE*f;
 if(argc!=6||!number(argv[4],&rate)||!number(argv[5],&ch)||rate<NBS_MIN_SAMPLE_RATE||rate>NBS_MAX_SAMPLE_RATE||ch<1||ch>NBS_MAX_CHANNELS){fprintf(stderr,"usage: nbs build <raw-s16le.pcm> <out.nbs> <sample-rate> <channels>\n");return 2;}
 align=ch*2u;raw=read_file(argv[2],&n);if(!raw){perror(argv[2]);return 2;}if(!n||n%align||n>UINT32_MAX-NBS_HEADER_SIZE){fprintf(stderr,"PCM input must be nonempty, frame-aligned, and fit in NBS v1\n");free(raw);return 1;}bytes=(uint32_t)n;
 memset(&head,0,sizeof head);head.magic=NBS_MAGIC;head.version_major=1;head.codec=NBS_CODEC_PCM_S16LE;head.channels=(uint16_t)ch;head.sample_rate=rate;head.bits_per_sample=16;head.block_align=(uint16_t)align;head.byte_rate=rate*align;head.data_offset=NBS_HEADER_SIZE;head.data_size=bytes;head.total_size=NBS_HEADER_SIZE+bytes;
 f=fopen(argv[3],"wb");if(!f){perror(argv[3]);free(raw);return 2;}if(fwrite(&head,1,sizeof head,f)!=sizeof head||fwrite(raw,1,n,f)!=n||fclose(f)){fprintf(stderr,"failed writing NBS output\n");free(raw);return 2;}free(raw);printf("Built NBS: %u Hz, %u channel(s), %u bytes\n",rate,ch,head.total_size);return 0;
}
static int run(const char*op,const char*path){
 size_t n;uint8_t*p;const char*why=0;NBS_ERROR e;
 if(!path){fprintf(stderr,"usage: nbs <build|validate|info> ...\n");return 2;}
 p=read_file(path,&n);if(!p){perror(path);return 2;}
 e=nbs_validate(p,n,&why);
 if(e){fprintf(stderr,"NBS: FAIL: %s (%s)\n",nbs_error_string(e),why?why:"");free(p);return 1;}
 if(!strcmp(op,"validate"))puts("NBS validation: PASS");
 else if(!strcmp(op,"info")){const NBS_HEADER*h=(const NBS_HEADER*)p;printf("NBS v%u.%u\nCodec: PCM signed 16-bit little-endian\nChannels: %u\nSample rate: %u Hz\nDuration: %.3f seconds\nPayload: %u bytes\nTotal: %u bytes\n",h->version_major,h->version_minor,h->channels,h->sample_rate,(double)h->data_size/h->byte_rate,h->data_size,h->total_size);}
 else{fprintf(stderr,"unknown command: %s\n",op);free(p);return 2;}
 free(p);return 0;
}
int main(int argc,char**argv){if(argc>=2&&!strcmp(argv[1],"build"))return build(argc,argv);if(argc!=3){fprintf(stderr,"usage: nbs <build|validate|info> ...\n");return 2;}return run(argv[1],argv[2]);}
