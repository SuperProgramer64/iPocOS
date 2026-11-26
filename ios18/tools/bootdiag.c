/* Local development diagnostics over the existing USB command channel. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(int argc,char**argv){
 if(argc<3){fprintf(stderr,"bootdiag cat FILE | ls DIR | exec PROGRAM [ARGS]\n");return 2;}
 if(!strcmp(argv[1],"exec")){execv(argv[2],argv+2);perror(argv[2]);return 1;}
 if(!strcmp(argv[1],"ls")){DIR*d=opendir(argv[2]);if(!d){perror(argv[2]);return 1;}struct dirent*e;while((e=readdir(d)))puts(e->d_name);closedir(d);return 0;}
 if(!strcmp(argv[1],"cat")){int f=open(argv[2],O_RDONLY);if(f<0){perror(argv[2]);return 1;}char b[65536];ssize_t n;while((n=read(f,b,sizeof b))>0){ssize_t p=0;while(p<n){ssize_t w=write(1,b+p,n-p);if(w<=0){close(f);return 1;}p+=w;}}close(f);return n<0?1:0;}
 return 2;
}
