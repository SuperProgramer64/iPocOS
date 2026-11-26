/* On-demand Calculator launch; follows Viva GPU's vctl FrontBoard approach. */
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <stdio.h>

int main(int argc,char **argv)
{
    if(argc>2){fprintf(stderr,"usage: calculator_open [bundle-identifier]\n");return 2;}
    @autoreleasepool {
        NSString *bundle=argc==2 ? [NSString stringWithUTF8String:argv[1]] : @"com.apple.calculator";
        if(!bundle.length || bundle.length>255 || [bundle rangeOfCharacterFromSet:
            [[NSCharacterSet characterSetWithCharactersInString:@"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-"] invertedSet]].location!=NSNotFound)
            return 2;
        dlopen("/System/Library/PrivateFrameworks/FrontBoardServices.framework/FrontBoardServices",RTLD_NOW);
        Class service=NSClassFromString(@"FBSOpenApplicationService");
        Class options=NSClassFromString(@"FBSOpenApplicationOptions");
        SEL endpoint=NSSelectorFromString(@"serviceWithDefaultShellEndpoint");
        SEL factory=NSSelectorFromString(@"optionsWithDictionary:");
        if(![service respondsToSelector:endpoint] || ![options respondsToSelector:factory])return 1;
        id target=((id(*)(id,SEL))[service methodForSelector:endpoint])(service,endpoint);
        id config=((id(*)(id,SEL,id))[options methodForSelector:factory])(options,factory,
            @{@"__UnlockDevice":@YES,@"__ActivateSuspended":@NO});
        SEL open=NSSelectorFromString(@"openApplication:withOptions:completion:");
        if(![target respondsToSelector:open])return 1;
        dispatch_semaphore_t done=dispatch_semaphore_create(0);
        __block int result=1;
        void(^completion)(id,NSError*)=^(id process,NSError *error){
            (void)process;
            if(error)fprintf(stderr,"Application open: %s\n",error.description.UTF8String);
            result=error?1:0;dispatch_semaphore_signal(done);
        };
        ((void(*)(id,SEL,id,id,id))[target methodForSelector:open])(target,open,
            bundle,config,completion);
        BOOL completed=NO;
        NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:10];
        while([deadline timeIntervalSinceNow]>0) {
            if(dispatch_semaphore_wait(done,DISPATCH_TIME_NOW)==0) { completed=YES;break; }
            [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
        }
        if(!completed)
            fprintf(stderr,"Application open timed out\n");
        else if(!result)printf("Application activation completed: %s\n",bundle.UTF8String);
        return result;
    }
}
