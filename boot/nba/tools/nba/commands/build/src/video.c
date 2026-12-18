#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "mknba.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static int run(char *const av[])
{
    pid_t p=fork(); int st=0;
    if(p<0) return 0;
    if(p==0) { int n=open("/dev/null",O_WRONLY); if(n>=0){dup2(n,2);close(n);} execvp(av[0],av); _exit(127); }
    return waitpid(p,&st,0)>=0 && WIFEXITED(st) && WEXITSTATUS(st)==0;
}
static int capture(char *const av[],char *out,size_t cap)
{
    int fd[2],st=0; pid_t p; size_t used=0;
    if(pipe(fd)) { return 0; }
    p=fork();
    if(p<0){close(fd[0]);close(fd[1]);return 0;}
    if(!p){close(fd[0]);dup2(fd[1],1);close(fd[1]);int n=open("/dev/null",O_WRONLY);if(n>=0){dup2(n,2);close(n);}execvp(av[0],av);_exit(127);}
    close(fd[1]); while(used+1<cap){ssize_t n=read(fd[0],out+used,cap-used-1);if(n<=0)break;used+=(size_t)n;} close(fd[0]);out[used]=0;
    return waitpid(p,&st,0)>=0 && WIFEXITED(st) && WEXITSTATUS(st)==0;
}
static int probe(const char *v,unsigned *fc,unsigned *fps)
{
    char c[64],r[64],nominal[64],duration[64],*end,*slash; unsigned long n,a,b;
    char *ca[]={"ffprobe","-v","error","-select_streams","v:0","-count_frames","-show_entries","stream=nb_read_frames","-of","default=nw=1:nk=1",(char*)v,NULL};
    char *ra[]={"ffprobe","-v","error","-select_streams","v:0","-show_entries","stream=avg_frame_rate","-of","default=nw=1:nk=1",(char*)v,NULL};
    char *na[]={"ffprobe","-v","error","-select_streams","v:0","-show_entries","stream=r_frame_rate","-of","default=nw=1:nk=1",(char*)v,NULL};
    char *da[]={"ffprobe","-v","error","-show_entries","format=duration","-of","default=nw=1:nk=1",(char*)v,NULL};
    if(!capture(ca,c,sizeof c)||!capture(ra,r,sizeof r)||
       !capture(na,nominal,sizeof nominal)||!capture(da,duration,sizeof duration)) return 0;
    errno=0;n=strtoul(c,&end,10);if(errno||end==c||n==0||n>UINT32_MAX)return 0;
    slash=strchr(r,'/');if(!slash)return 0;*slash=0;
    errno=0;a=strtoul(r,&end,10);if(errno||end==r)return 0;
    errno=0;b=strtoul(slash+1,&end,10);if(errno||end==slash+1||b==0)return 0;
    *fc=(unsigned)n;*fps=(unsigned)((a+b/2)/b);
    printf("Source timing: %u decoded frames, avg_frame_rate=%s, r_frame_rate=%s, duration=%s seconds.\\n",
           *fc,r,nominal,duration);
    return *fps>0&&*fps<=65535;
}
static unsigned pngs(const char *p)
{
    DIR*d=opendir(p);struct dirent*e;unsigned n=0;if(!d)return 0;
    while((e=readdir(d))) {size_t l=strlen(e->d_name);if(l>4&&!strcasecmp(e->d_name+l-4,".png"))n++;}
    closedir(d);return n;
}
static int read_ini(const char *path, unsigned *fc, unsigned *fps,
                    char *source, size_t source_cap)
{
    FILE *f=fopen(path,"r");
    char line[256];
    int got_fc=0,got_fps=0,got_source=0;
    if(!f) return 0;
    while(fgets(line,sizeof line,f)) {
        char *key=line,*value,*eq,*tail;
        unsigned long number;
        while(isspace((unsigned char)*key)) key++;
        if(!*key||*key=='#'||*key==';'||*key=='[') continue;
        eq=strchr(key,'=');
        if(!eq) continue;
        *eq++='\0';
        tail=key+strlen(key);
        while(tail>key&&isspace((unsigned char)tail[-1])) *--tail='\0';
        while(isspace((unsigned char)*eq)) eq++;
        tail=eq+strlen(eq);
        while(tail>eq&&isspace((unsigned char)tail[-1])) *--tail='\0';
        if(strcmp(key,"source")==0) {
            if(strlen(eq)>=source_cap) continue;
            strcpy(source,eq);
            got_source=1;
            continue;
        }
        errno=0;
        number=strtoul(eq,&value,10);
        if(errno||value==eq||*value||number==0||number>UINT32_MAX) continue;
        if(strcmp(key,"frame_count")==0) { *fc=(unsigned)number; got_fc=1; }
        else if(strcmp(key,"fps")==0) { *fps=(unsigned)number; got_fps=1; }
    }
    fclose(f);
    return got_source&&got_fc&&got_fps;
}

int nba_prepare_video_source(const char *video,char *dir,size_t cap)
{
    char parent[PATH_MAX],base[PATH_MAX],root[PATH_MAX],ini[PATH_MAX],pattern[PATH_MAX],metadata_source[PATH_MAX]={0};
    const char*slash,*name,*dot;struct stat st;unsigned vfc=0,vfps=0,mfc=0,mfps=0,n;
    if(!video||!dir||!cap||stat(video,&st)||!S_ISREG(st.st_mode)){fprintf(stderr,"nba build: MP4 input does not exist or is not a regular file: %s\n",video?video:"(null)");return 0;}
    slash=strrchr(video,'/');if(slash){size_t z=(size_t)(slash-video);if(!z)z=1;if(z>=sizeof parent)return 0;memcpy(parent,video,z);parent[z]=0;name=slash+1;}else{strcpy(parent,".");name=video;}
    if(strlen(name)>=sizeof base) { return 0; }
    strcpy(base,name);dot=strrchr(base,'.');if(dot&&!strcasecmp(dot,".mp4"))base[dot-base]=0;if(!*base)return 0;
    if(snprintf(root,sizeof root,"%s/frames",parent)>=(int)sizeof root||snprintf(dir,cap,"%s/%s",root,base)>=(int)cap||snprintf(ini,sizeof ini,"%s/metadata.ini",dir)>=(int)sizeof ini||snprintf(pattern,sizeof pattern,"%s/frame_%%06d.png",dir)>=(int)sizeof pattern)return 0;
    if(!probe(video,&vfc,&vfps)){fprintf(stderr,"nba build: ffprobe could not determine video frame count/FPS. Install ffmpeg.\n");return 0;}
    if(mkdir(root,0755)&&errno!=EEXIST)return 0;
    if(mkdir(dir,0755)&&errno!=EEXIST)return 0;
    n=pngs(dir);
    if(!n){char*av[]={"ffmpeg","-v","error","-i",(char*)video,"-map","0:v:0","-an","-vsync","0","-start_number","1",pattern,NULL};printf("Extracting %u frames at %u FPS into %s\n",vfc,vfps,dir);if(!run(av)){fprintf(stderr,"nba build: ffmpeg frame extraction failed.\n");return 0;}n=pngs(dir);}
    if(access(ini,F_OK)){FILE*f=fopen(ini,"w");if(!f)return 0;fprintf(f,"; Generated from %s\nsource = %s\nframe_count = %u\nfps = %u\n",name,name,vfc,vfps);if(fclose(f))return 0;strcpy(metadata_source,name);mfc=vfc;mfps=vfps;printf("Created %s\n",ini);}
    else if(!read_ini(ini,&mfc,&mfps,metadata_source,sizeof metadata_source)){fprintf(stderr,"nba build: metadata.ini must define source, frame_count and fps.\n");return 0;}
    if(strcmp(metadata_source,name)!=0||mfc!=vfc||mfps!=vfps){fprintf(stderr,"nba build: metadata/video mismatch (metadata %u frames @ %u FPS; video %u frames @ %u FPS).\n",mfc,mfps,vfc,vfps);return 0;}
    if(n!=vfc){fprintf(stderr,"nba build: frame/video mismatch (%u PNGs; MP4 has %u frames). Remove the incomplete frame folder to re-extract.\n",n,vfc);return 0;}
    printf("Source validated: %u frames @ %u FPS; video, metadata and PNGs match.\n",vfc,vfps);return 1;
}
