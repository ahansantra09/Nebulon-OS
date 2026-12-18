/* Single NBA host executable: all operations are subcommands. */
#include <stdio.h>
#include <string.h>
extern int nba_cmd_build(int, char **);
extern int nba_cmd_generate(int, char **);
extern int nba_cmd_view(int, char **);
extern int nba_cmd_sign(int, char **);
extern int nba_cmd_verify(int, char **);
static int dispatch(const char *name,int argc,char **argv) {
 if(!strcmp(name,"build")) return nba_cmd_build(argc,argv);
 if(!strcmp(name,"generate")) return nba_cmd_generate(argc,argv);
 if(!strcmp(name,"view")) return nba_cmd_view(argc,argv);
 if(!strcmp(name,"sign")) return nba_cmd_sign(argc,argv);
 if(!strcmp(name,"verify")) return nba_cmd_verify(argc,argv);
 return -1;
}
int main(int argc,char **argv) {
 if(argc<2){fprintf(stderr,"Usage: nba <build|generate|view|sign|verify> [arguments]\\n");return 2;}
 int r=dispatch(argv[1],argc-1,argv+1);
 if(r<0){fprintf(stderr,"Unknown nba command: %s\\n",argv[1]);return 2;}
 return r;
}