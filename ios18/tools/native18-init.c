/* Isolated read-only boot probe: no existing iOS16 Data mounts or account services. */
#include "mini.h"
static void say(const char *s){sysctlbyname("kern.hakios.say",NULL,NULL,s,strlen(s));}
static int run(char **argv,const char *expected,const char *pass,const char *fail) {
 char *env[]={"DYLD_LIBRARY_PATH=/var/root/ios18poc-native/lib","DYLD_FRAMEWORK_PATH=/var/root/ios18poc-native/Frameworks","HOME=/var/root","PATH=/bin",NULL};
 int fds[2],status=-1;char output[128];size_t n=0;
 if(pipe(fds)!=0){say("NATIVE18_PIPE_FAIL");return 126;}
 pid_t p=fork();if(p==0){close(fds[0]);dup2(fds[1],1);close(fds[1]);execve(argv[0],argv,env);return 127;}
 close(fds[1]);if(p<0){close(fds[0]);say("NATIVE18_FORK_FAIL");return 126;}
 while(n<sizeof(output)-1){ssize_t got=read(fds[0],output+n,sizeof(output)-1-n);if(got<=0)break;n+=(size_t)got;}
 output[n]=0;close(fds[0]);pid_t got=wait4(p,&status,0,NULL);
 say("NATIVE18_STDOUT:");say(output);
 int ok=got==p&&status==0&&!strcmp(output,expected);say(ok?pass:fail);return ok?0:1;
}
int main(int argc,char **argv,char **envp){
 (void)argc;(void)argv;(void)envp;
 mount("devfs","/dev",0,NULL);
 int fd=open("/dev/console",O_RDWR,0);dup2(fd,0);dup2(fd,1);dup2(fd,2);if(fd>2)close(fd);
 printf("\nNATIVE18_PROBE_BEGIN: static PID1, original 22G100 instructions\n");
 char *expr[]={"/var/root/ios18poc-native/bin/expr","6","*","7",NULL};
 say("NATIVE18_PROBE_BEGIN: 22G100 original instructions");
 int first=run(expr,"42\n","NATIVE18_EXPR_PASS exit=0 output=42","NATIVE18_EXPR_FAIL");if(getpid()!=1)return first;
 char *cat[]={"/var/root/ios18poc-native/bin/cat","/etc/ios18-probe",NULL};
 int second=run(cat,"iOS18.6.2 22G100 native-PAuth userland probe\n","NATIVE18_CAT_PASS exit=0 output=expected","NATIVE18_CAT_FAIL");if(getpid()!=1)return second;
 say(first==0&&second==0?"NATIVE18_ALL_PASS":"NATIVE18_FAILED");usleep(2000000);reboot(0x08);for(;;)usleep(1000000);
}
