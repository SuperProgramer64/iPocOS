#include "mini.h"
static void say(const char*s){sysctlbyname("kern.hakios.say",NULL,NULL,s,strlen(s));}
int main(int argc,char**argv,char**envp){
 (void)argc;(void)argv;(void)envp;mount("devfs","/dev",0,NULL);
 int fd=open("/dev/console",O_RDWR,0);dup2(fd,0);dup2(fd,1);dup2(fd,2);if(fd>2)close(fd);
 say("NATIVE18_LAUNCHD_BOOTSTRAP_BEGIN");
 if(mount("ramfs","/private/var",0,NULL)!=0){say("NATIVE18_LAUNCHD_RAMFS_FAIL");reboot(0x08);for(;;)usleep(1000000);}
 const char*dirs[]={"/private/var/run","/private/var/tmp","/private/var/db","/private/var/db/com.apple.xpc.launchd","/private/var/db/com.apple.xpc.launchd/config","/private/var/log","/private/var/root","/private/var/mobile","/private/var/containers",NULL};
 for(unsigned i=0;dirs[i];i++)mkdir(dirs[i],0755);chmod("/private/var/tmp",01777);
 symlink("/ios18poc-native","/private/var/root/ios18poc-native");
 char*a[]={"/sbin/launchd",NULL};char*e[]={"PATH=/bin:/sbin:/usr/bin:/usr/sbin","HOME=/var/root",NULL};
 say("NATIVE18_LAUNCHD_EXEC: original 22G100 launchd, dyld and libraries");execve("/sbin/launchd18",a,e);
 say("NATIVE18_LAUNCHD_EXEC_FAILED");reboot(0x08);for(;;)usleep(1000000);
}
