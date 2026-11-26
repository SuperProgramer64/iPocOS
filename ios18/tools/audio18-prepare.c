#include <errno.h>
#include <stdio.h>
#include <sys/mount.h>
int main(void){if(mount("bindfs","/System/Library/Audio/Plug-Ins/HAL",MNT_RDONLY,"/redwood/hal")){perror("HakiOS18 audio HAL bind");return 1;}puts("HakiOS18: public AudioServerPlugIn HAL mounted");return 0;}
