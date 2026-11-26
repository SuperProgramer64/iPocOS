#import <Foundation/Foundation.h>
#include <errno.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
int renameatx_np(int,const char*,int,const char*,unsigned);
static int traced_renameatx(int a,const char*b,int c,const char*d,unsigned flags){int r=renameatx_np(a,b,c,d,flags);int e=errno;fprintf(stderr,"FS18 renameatx flags=%#x result=%d errno=%d source=%s target=%s\n",flags,r,e,b,d);errno=e;return r;}
__attribute__((used))static struct{const void*replacement;const void*original;}trace[]__attribute__((section("__DATA,__interpose")))={{(void*)traced_renameatx,(void*)renameatx_np}};
int main(){@autoreleasepool{
 NSString*dir=[@"/private/var/tmp/fs18-probe-" stringByAppendingString:[NSUUID UUID].UUIDString];NSError*error=nil;BOOL made=[[NSFileManager defaultManager]createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:&error];if(!made){NSLog(@"mkdir failed %@",error);return 1;}
 NSString*file=[dir stringByAppendingPathComponent:@"atomic.plist"];
 for(int i=0;i<3;i++){NSData*d=[[NSString stringWithFormat:@"generation-%d",i]dataUsingEncoding:NSUTF8StringEncoding];error=nil;BOOL ok=[d writeToFile:file options:NSDataWritingAtomic error:&error];printf("FS18 atomic generation=%d ok=%d readback=%d error=%s\n",i,ok,[[NSData dataWithContentsOfFile:file]isEqualToData:d],error.description.UTF8String?:"none");}
 NSString*a=[dir stringByAppendingPathComponent:@"a"],*b=[dir stringByAppendingPathComponent:@"b"];[@"a" writeToFile:a atomically:NO encoding:NSUTF8StringEncoding error:nil];[@"b" writeToFile:b atomically:NO encoding:NSUTF8StringEncoding error:nil];for(unsigned flag=1;flag<=4;flag*=2){errno=0;int r=renameatx_np(AT_FDCWD,a.fileSystemRepresentation,AT_FDCWD,b.fileSystemRepresentation,flag);printf("FS18 direct flag=%u result=%d errno=%d\n",flag,r,errno);}
 [[NSFileManager defaultManager]removeItemAtPath:dir error:nil];return 0;
}}
