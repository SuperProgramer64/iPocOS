/* On-demand graphics cache A/B control. No sampler, worker, or rendering hooks. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>

int main(int argc,char **argv)
{
    int value=0;size_t size=sizeof(value);
    if(argc>2 || (argc==2 && strcmp(argv[1],"0") && strcmp(argv[1],"1") &&
        strcmp(argv[1],"2") && strcmp(argv[1],"4") && strcmp(argv[1],"8"))){
        fprintf(stderr,"usage: gpu_sync_control [0|1|2|4|8]\n"
            "0 configured; 1 full; 2 CPU dirty; 4 surface seed; 8 deferred after\n");return 2;
    }
    if(argc==2){
        value=argv[1][0]-'0';
        if(sysctlbyname("kern.hakios.csf_full_sync",NULL,NULL,&value,sizeof(value))){
            perror("set csf_full_sync");return 1;
        }
    }
    if(sysctlbyname("kern.hakios.csf_full_sync",&value,&size,NULL,0)){
        perror("read csf_full_sync");return 1;
    }
    printf("csf_full_sync=%d\n",value);return 0;
}
