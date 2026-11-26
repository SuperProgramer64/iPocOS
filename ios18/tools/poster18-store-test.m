#import <Foundation/Foundation.h>
#include <assert.h>
#include <sys/xattr.h>

#import "poster18-store.m"

int main(void)
{
    @autoreleasepool {
        assert(storePath(@"/var/mobile/Library/PosterBoard"));
        assert(storePath(@"/private/var/mobile/Library/SpringBoard/PRDataStore_61"));
        assert(storePath(@"/var/mobile/Containers/Data/Application/A/Library/PRBPosterExtensionDataStore"));
        assert(!storePath(@"/var/mobile/Library/Accounts"));
        assert(!storePath(@"/var/mobile/Library/PosterBoard/../../Accounts"));
        assert(!storePath(@"/var/mobile/Containers/Data/Application/A/Documents/PRDataStore_61"));
        assert(!storePath(@"/var/root/Library/PosterBoard"));
        NSURL *dir = [NSURL fileURLWithPath:[NSTemporaryDirectory()
            stringByAppendingPathComponent:NSUUID.UUID.UUIDString] isDirectory:YES];
        NSFileManager *fm = NSFileManager.defaultManager;
        assert([fm createDirectoryAtURL:dir withIntermediateDirectories:NO attributes:nil error:nil]);
        assert(readStoreClass(dir) == nil);
        assert(writeStoreClass(dir, @"NSURLFileProtectionCompleteUntilFirstUserAuthentication"));
        NSURL *renamed = [[dir URLByDeletingLastPathComponent]
            URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
        assert([fm moveItemAtURL:dir toURL:renamed error:nil]);
        assert([readStoreClass(renamed) isEqualToString:@"NSURLFileProtectionCompleteUntilFirstUserAuthentication"]);
        assert(!writeStoreClass(renamed, @42));
        assert(!writeStoreClass(dir, @"NSURLFileProtectionNone"));
        assert([fm removeItemAtURL:renamed error:nil]);
        puts("PosterBoard path scope, stored class, and rename round trip passed");
    }
}
