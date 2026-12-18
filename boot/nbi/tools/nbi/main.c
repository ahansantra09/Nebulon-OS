#include "nbi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
static int number(const char*s,uint32_t*out){char*e;unsigned long v;if(!s||!*s)return 0;v=strtoul(s,&e,10);if(*e||v>UINT32_MAX)return 0;*out=(uint32_t)v;return 1;}
static uint8_t *read_file(const char*p,size_t*n){FILE*f=fopen(p,"rb");long z;uint8_t*b;if(!f)return NULL;if(fseek(f,0,SEEK_END)||(z=ftell(f))<0||fseek(f,0,SEEK_SET)){fclose(f);return NULL;}b=(uint8_t*)malloc((size_t)z);if(!b){fclose(f);return NULL;}if(fread(b,1,(size_t)z,f)!=(size_t)z){free(b);fclose(f);return NULL;}fclose(f);*n=(size_t)z;return b;}
static int build(int argc,char**argv){
 uint32_t w,h,fmt;uint64_t bytes;size_t n;uint8_t*raw;NBI_HEADER head;FILE*f;
 if(argc!=6||!number(argv[4],&w)||!number(argv[5],&h)||!w||!h||w>NBI_MAX_WIDTH||h>NBI_MAX_HEIGHT){fprintf(stderr,"usage: nbi build <raw-pixels> <out.nbi> <width> <height> [format]\n");return 2;}
 fmt=NBI_PIXFMT_BGRA8888;bytes=(uint64_t)w*h*4u;if(bytes>UINT32_MAX){fprintf(stderr,"image too large\n");return 2;}
 raw=read_file(argv[2],&n);if(!raw){perror(argv[2]);return 2;}if(n!=(size_t)bytes){fprintf(stderr,"raw pixel input must be exactly %llu bytes\n",(unsigned long long)bytes);free(raw);return 1;}
 memset(&head,0,sizeof head);head.magic=NBI_MAGIC;head.version_major=1;head.width=w;head.height=h;head.pixel_format=(uint16_t)fmt;head.stride=w*4u;head.data_offset=NBI_HEADER_SIZE;head.data_size=(uint32_t)bytes;head.total_size=NBI_HEADER_SIZE+(uint32_t)bytes;
 f=fopen(argv[3],"wb");if(!f){perror(argv[3]);free(raw);return 2;}if(fwrite(&head,1,sizeof head,f)!=sizeof head||fwrite(raw,1,n,f)!=n||fclose(f)){fprintf(stderr,"failed writing NBI output\n");free(raw);return 2;}free(raw);printf("Built NBI: %ux%u, %u bytes\n",w,h,head.total_size);return 0;
}
static int run(const char *op,const char *path) {
 FILE *f; size_t n; uint8_t *p; const char *why=NULL; NBI_ERROR e;
 if(!path) { fprintf(stderr,"usage: nbi <build|validate|info> ...\n"); return 2; }
 p=read_file(path,&n); if(!p){perror(path);return 2;}
 e=nbi_validate(p,n,&why);
 if(e!=NBI_SUCCESS){fprintf(stderr,"NBI: FAIL: %s (%s)\n",nbi_error_string(e),why?why:"");free(p);return 1;}
 if(strcmp(op,"validate")==0) puts("NBI validation: PASS");
 else if(strcmp(op,"info")==0){const NBI_HEADER*h=(const NBI_HEADER*)p;printf("NBI v%u.%u\nDimensions: %ux%u\nPixel format: %s\nStride: %u\nPayload: %u bytes\nTotal: %u bytes\n",h->version_major,h->version_minor,h->width,h->height,h->pixel_format==NBI_PIXFMT_BGRA8888?"BGRA8888":"RGBA8888",h->stride,h->data_size,h->total_size);}
 else {fprintf(stderr,"unknown command: %s\n",op);free(p);return 2;}
 free(p);return 0;
}
int main(int argc,char **argv){if(argc>=2&&!strcmp(argv[1],"build"))return build(argc,argv);if(argc!=3){fprintf(stderr,"usage: nbi <build|validate|info> ...\n");return 2;}return run(argv[1],argv[2]);}
