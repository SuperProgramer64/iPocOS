#include <stdio.h>
#include <sys/mount.h>
int main(void){if(mount("bindfs","/System/Library/Audio/Plug-Ins/HAL",MNT_RDONLY,"/redwood/hal")){perror("audio18 HAL bind");return 1;}if(mount("bindfs","/System/Library/xpc",MNT_RDONLY,"/redwood/xpc")){perror("native18 job cache bind");return 1;}puts("PERIPHERAL18: HAL and native job cache mounted");return 0;}
