/* Explicit finite lease: expiry is enforced by the kernel even if USB disconnects. */
#include <errno.h>
#include <notify.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/sysctl.h>
int main(int argc,char **argv)
{
 if(argc!=2){fprintf(stderr,"usage: diagnostic_control SECONDS (0 stops, maximum 600)\n");return 2;}
 char *end=NULL;long n=strtol(argv[1],&end,10);
 if(!end || *end || n<0 || n>600)return 2;
 int seconds=(int)n;
 if(sysctlbyname("kern.hakios.diagnostic_seconds",NULL,NULL,&seconds,sizeof(seconds))){perror("diagnostic_seconds");return 1;}
 if(seconds && notify_post("com.hakios.diagnostics")!=NOTIFY_STATUS_OK){fprintf(stderr,"diagnostic notification failed; lease still expires automatically\n");return 1;}
 printf("diagnostic_seconds=%d\n",seconds);
 return 0;
}
