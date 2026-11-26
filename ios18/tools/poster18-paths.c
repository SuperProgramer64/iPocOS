#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void check(const char *root)
{
    DIR *directory = opendir(root);
    if (!directory)
        return;
    struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.')
            continue;
        char file[1024];
        int count = snprintf(file, sizeof(file),
            "%s/%s/.com.apple.mobile_container_manager.metadata.plist",root,entry->d_name);
        if (count < 0 || (size_t)count >= sizeof(file))
            continue;
        int fd = open(file, O_RDONLY);
        if (fd < 0)
            continue;
        unsigned char data[8192];
        ssize_t size = read(fd, data, sizeof(data));
        close(fd);
        if (size <= 0)
            continue;
        CFDataRef serialized = CFDataCreate(NULL, data, size);
        CFPropertyListRef plist = CFPropertyListCreateWithData(NULL, serialized, 0, NULL, NULL);
        CFRelease(serialized);
        if (!plist)
            continue;
        if (CFGetTypeID(plist) == CFDictionaryGetTypeID()) {
            CFStringRef name = CFDictionaryGetValue(plist, CFSTR("MCMMetadataIdentifier"));
            if (name && CFGetTypeID(name) == CFStringGetTypeID() &&
                (CFStringFind(name, CFSTR("poster"), kCFCompareCaseInsensitive).location != kCFNotFound ||
                 CFStringFind(name, CFSTR("wallpaper"), kCFCompareCaseInsensitive).location != kCFNotFound)) {
                char identifier[256];
                if (CFStringGetCString(name, identifier, sizeof(identifier), kCFStringEncodingUTF8))
                    printf("%s %s/%s\n", identifier, root, entry->d_name);
            }
        }
        CFRelease(plist);
    }
    closedir(directory);
}

int main(void)
{
    check("/var/mobile/Containers/Data/Application");
    check("/var/mobile/Containers/Shared/AppGroup");
    check("/var/containers/Shared/SystemGroup");
    return 0;
}
