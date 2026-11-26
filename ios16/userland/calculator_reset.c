/* Finite test helper: terminate only Calculator to recreate its client buffers. */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>

int proc_listpids(uint32_t type,uint32_t typeinfo,void *buffer,int buffersize);
int proc_name(int pid,void *buffer,uint32_t buffersize);

int main(int argc,char **argv)
{
    (void)argv;
    if(argc!=1){fprintf(stderr,"usage: calculator_reset\n");return 2;}
    int pids[2048];
    int bytes=proc_listpids(1,0,pids,sizeof(pids));
    if(bytes<0){perror("proc_listpids");return 1;}
    if(bytes>=(int)sizeof(pids)){fprintf(stderr,"process list truncated\n");return 1;}
    unsigned closed=0;
    for(unsigned i=0;i<(unsigned)bytes/sizeof(int);i++){
        char name[64]={0};
        if(pids[i]<=1 || proc_name(pids[i],name,sizeof(name))<=0 || strcmp(name,"Calculator"))continue;
        if(kill(pids[i],SIGTERM) && errno!=ESRCH){perror("terminate Calculator");return 1;}
        printf("Calculator pid %d: SIGTERM sent\n",pids[i]);closed++;
        unsigned attempt;
        for(attempt=0;attempt<100;attempt++){
            memset(name,0,sizeof(name));
            if(proc_name(pids[i],name,sizeof(name))<=0 || strcmp(name,"Calculator"))break;
            usleep(100000);
        }
        if(attempt==100){fprintf(stderr,"Calculator did not exit; no stronger signal sent\n");return 1;}
    }
    printf("Calculator processes closed: %u\n",closed);
    return 0;
}
