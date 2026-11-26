#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <string.h>
int main(){io_registry_entry_t arm=IORegistryEntryFromPath(MACH_PORT_NULL,"IODeviceTree:/arm-io");io_iterator_t it=0;IORegistryEntryGetChildIterator(arm,"IODeviceTree",&it);io_registry_entry_t e;while((e=IOIteratorNext(it))){char name[128]={0};IORegistryEntryGetName(e,name);CFTypeRef p=IORegistryEntryCreateCFProperty(e,CFSTR("device_type"),0,0);if(p&&CFGetTypeID(p)==CFDataGetTypeID())printf("DT %s type=%.*s\n",name,(int)CFDataGetLength(p),CFDataGetBytePtr(p));if(p)CFRelease(p);IOObjectRelease(e);}IOObjectRelease(it);IOObjectRelease(arm);
 const char*cls[]={"IOMobileFramebuffer","AppleCLCD","AppleDCP","AppleARMBacklight"};for(int n=0;n<4;n++){it=0;IOServiceGetMatchingServices(MACH_PORT_NULL,IOServiceMatching(cls[n]),&it);while((e=IOIteratorNext(it))){char name[128]={0};IORegistryEntryGetName(e,name);printf("SERVICE %s name=%s\n",cls[n],name);IOObjectRelease(e);}IOObjectRelease(it);}return 0;}
