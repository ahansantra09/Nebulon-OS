#include "nbi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int run(const char *op,const char *path) {
    FILE *f; long z; uint8_t *p; const char *why=NULL; NBI_ERROR e;
    if(!path) { fprintf(stderr,"usage: nbi <validate|info> <file.nbi>\n"); return 2; }
    f=fopen(path,"rb"); if(!f){perror(path);return 2;}
    if(fseek(f,0,SEEK_END)||((z=ftell(f))<0)||fseek(f,0,SEEK_SET)){fclose(f);return 2;}
    p=(uint8_t*)malloc((size_t)z); if(!p){fclose(f);return 2;}
    if(fread(p,1,(size_t)z,f)!=(size_t)z){free(p);fclose(f);return 2;} fclose(f);
    e=nbi_validate(p,(size_t)z,&why);
    if(e!=NBI_SUCCESS){fprintf(stderr,"NBI: FAIL: %s (%s)\n",nbi_error_string(e),why?why:"");free(p);return 1;}
    if(strcmp(op,"validate")==0) puts("NBI validation: PASS");
    else if(strcmp(op,"info")==0){const NBI_HEADER*h=(const NBI_HEADER*)p;printf("NBI v%u.%u\nDimensions: %ux%u\nPixel format: %s\nStride: %u\nPayload: %u bytes\nTotal: %u bytes\n",h->version_major,h->version_minor,h->width,h->height,h->pixel_format==NBI_PIXFMT_BGRA8888?"BGRA8888":"RGBA8888",h->stride,h->data_size,h->total_size);}
    else {fprintf(stderr,"unknown command: %s\n",op);free(p);return 2;}
    free(p);return 0;
}
int main(int argc,char **argv){if(argc!=3){fprintf(stderr,"usage: nbi <validate|info> <file.nbi>\n");return 2;}return run(argv[1],argv[2]);}
