#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurfaceRef.h>
#include <sys/sysctl.h>
#include <stdint.h>
#include <string.h>
static void say(const char*s){sysctlbyname("kern.hakios.say",NULL,NULL,(void*)s,strlen(s));}
static void setnum(CFMutableDictionaryRef d,CFStringRef key,int value){CFNumberRef n=CFNumberCreate(NULL,kCFNumberIntType,&value);CFDictionarySetValue(d,key,n);CFRelease(n);}
int main(void){
 say("IOSURFACE18_PROBE_BEGIN");
 CFMutableDictionaryRef d=CFDictionaryCreateMutable(NULL,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
 setnum(d,kIOSurfaceWidth,127);setnum(d,kIOSurfaceHeight,63);setnum(d,kIOSurfaceBytesPerElement,4);setnum(d,kIOSurfacePixelFormat,0x42475241);
 IOSurfaceRef s=IOSurfaceCreate(d);CFRelease(d);if(!s){say("IOSURFACE18_CREATE_FAIL");return 1;}
 if(IOSurfaceGetWidth(s)!=127||IOSurfaceGetHeight(s)!=63||IOSurfaceGetBytesPerElement(s)!=4||IOSurfaceGetPixelFormat(s)!=0x42475241){say("IOSURFACE18_GEOMETRY_FAIL");CFRelease(s);return 2;}
 size_t row=IOSurfaceGetBytesPerRow(s);if(row<508||IOSurfaceGetAllocSize(s)<row*63){say("IOSURFACE18_ALLOCATION_FAIL");CFRelease(s);return 3;}
 if(IOSurfaceLock(s,0,NULL)!=0){say("IOSURFACE18_LOCK_FAIL");CFRelease(s);return 4;}
 uint8_t*base=IOSurfaceGetBaseAddress(s);if(!base){say("IOSURFACE18_BASE_FAIL");CFRelease(s);return 5;}
 uint32_t first=0xff123456,last=0xff987654;memcpy(base,&first,4);memcpy(base+62*row+126*4,&last,4);IOSurfaceUnlock(s,0,NULL);
 if(IOSurfaceLock(s,0,NULL)!=0){say("IOSURFACE18_RELOCK_FAIL");CFRelease(s);return 6;}
 base=IOSurfaceGetBaseAddress(s);uint32_t a,b;memcpy(&a,base,4);memcpy(&b,base+62*row+126*4,4);IOSurfaceUnlock(s,0,NULL);
 int ok=a==first&&b==last;CFRelease(s);say(ok?"IOSURFACE18_PASS":"IOSURFACE18_PIXELS_FAIL");return ok?0:7;
}
