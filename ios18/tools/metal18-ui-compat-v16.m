/* iOS18 command-buffer responsibility metadata, kept separate from the tested GPU backend. */
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <sys/sysctl.h>
#include <stdio.h>
#include <string.h>
static char responsibleKey;
static void setResponsibleTasks(id self,SEL cmd,const uint32_t *ids,NSUInteger count){
 (void)cmd;
 if(count>4096 || (count&&!ids))return;
 NSData *data=count?[NSData dataWithBytes:ids length:count*sizeof(*ids)]:nil;
 objc_setAssociatedObject(self,&responsibleKey,data,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}
static BOOL installMetadata(Class cls){
 SEL sel=sel_registerName("setResponsibleTaskIDs:count:");
 if(!cls)return NO;
 unsigned count=0;Method*methods=class_copyMethodList(cls,&count);BOOL own=NO;
 for(unsigned i=0;i<count;i++)if(method_getName(methods[i])==sel)own=YES;
 free(methods);if(own)return NO;
 return class_addMethod(cls,sel,(IMP)setResponsibleTasks,"v@:^IQ");
}
#ifdef HOST_TEST
#include <assert.h>
@interface AbstractMetadataBuffer:NSObject
- (void)setResponsibleTaskIDs:(const uint32_t*)ids count:(NSUInteger)count;
@end
@implementation AbstractMetadataBuffer
- (void)setResponsibleTaskIDs:(const uint32_t*)ids count:(NSUInteger)count{assert(!"abstract Metal base method called");}
@end
@interface MetadataTestBuffer:AbstractMetadataBuffer @end
@implementation MetadataTestBuffer @end
int main(){@autoreleasepool{
 Class cls=[MetadataTestBuffer class];assert(class_getInstanceMethod(cls,sel_registerName("setResponsibleTaskIDs:count:")));assert(installMetadata(cls));assert(!installMetadata(cls));
 id obj=[MetadataTestBuffer new];uint32_t ids[]={7,42};void(*call)(id,SEL,const uint32_t*,NSUInteger)=(void*)class_getMethodImplementation(cls,sel_registerName("setResponsibleTaskIDs:count:"));call(obj,sel_registerName("setResponsibleTaskIDs:count:"),ids,2);ids[0]=99;NSData*data=objc_getAssociatedObject(obj,&responsibleKey);assert(data.length==8&&((const uint32_t*)data.bytes)[0]==7);call(obj,sel_registerName("setResponsibleTaskIDs:count:"),NULL,0);assert(!objc_getAssociatedObject(obj,&responsibleKey));return 0;}}
#else
__attribute__((constructor))static void loadCompat(void){@autoreleasepool{
 if(strcmp(getprogname(),"backboardd") && strcmp(getprogname(),"iconservicesagent") && strcmp(getprogname(),"SpringBoard"))return;
 void *bundle=dlopen("/redwood/lib/HakiosMetal.bundle/HakiosMetal",RTLD_LAZY|RTLD_LOCAL);
 Class cls=objc_getClass("VMCommandBuffer");BOOL added=installMetadata(cls);char msg[256];
 snprintf(msg,sizeof msg,"METAL18_COMPAT: bundle=%d VMCommandBuffer=%d responsibility_method_added=%d",bundle!=NULL,cls!=Nil,added);
 sysctlbyname("kern.hakios.say",NULL,NULL,msg,strlen(msg));
}}
#endif
