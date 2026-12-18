#include "nbs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int run(const char*op,const char*path){
 FILE*f;long z;uint8_t*p;const char*why=0;NBS_ERROR e;
 if(!path){fprintf(stderr,"usage: nbs <validate|info> <file.nbs>\n");return 2;}
 f=fopen(path,"rb");if(!f){perror(path);return 2;}
 if(fseek(f,0,SEEK_END)||(z=ftell(f))<0||fseek(f,0,SEEK_SET)){fclose(f);return 2;}
 p=(uint8_t*)malloc((size_t)z);if(!p){fclose(f);return 2;}
 if(fread(p,1,(size_t)z,f)!=(size_t)z){free(p);fclose(f);return 2;}fclose(f);
 e=nbs_validate(p,(size_t)z,&why);
 if(e){fprintf(stderr,"NBS: FAIL: %s (%s)\n",nbs_error_string(e),why?why:"");free(p);return 1;}
 if(!strcmp(op,"validate"))puts("NBS validation: PASS");
 else if(!strcmp(op,"info")){const NBS_HEADER*h=(const NBS_HEADER*)p;printf("NBS v%u.%u\nCodec: PCM signed 16-bit little-endian\nChannels: %u\nSample rate: %u Hz\nDuration: %.3f seconds\nPayload: %u bytes\nTotal: %u bytes\n",h->version_major,h->version_minor,h->channels,h->sample_rate,(double)h->data_size/h->byte_rate,h->data_size,h->total_size);}
 else{fprintf(stderr,"unknown command: %s\n",op);free(p);return 2;}
 free(p);return 0;
}
int main(int argc,char**argv){if(argc!=3){fprintf(stderr,"usage: nbs <validate|info> <file.nbs>\n");return 2;}return run(argv[1],argv[2]);}
