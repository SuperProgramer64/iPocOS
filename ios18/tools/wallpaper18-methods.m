#import <UIKit/UIKit.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    @autoreleasepool {
        const char *framework = "/System/Library/PrivateFrameworks/SpringBoard.framework/SpringBoard";
        if (!dlopen(framework, RTLD_LAZY | RTLD_LOCAL)) {
            fprintf(stderr, "%s\n", dlerror());
            return 1;
        }
        int count = objc_getClassList(NULL, 0);
        Class *classes = (Class *)calloc(count, sizeof(Class));
        count = objc_getClassList(classes, count);
        const char *wanted[] = {
            "_setupWallpaperViewWithImage:", "_newWallpaperViewForVariant:",
            "_layoutWallpaperView", "wallpaperContainerView", "_viewForWallpaperWrapper"
        };
        for (int i = 0; i < count; ++i) {
            unsigned methods_count;
            Method *methods = class_copyMethodList(classes[i], &methods_count);
            for (unsigned j = 0; j < methods_count; ++j) {
                const char *name = sel_getName(method_getName(methods[j]));
                for (size_t k = 0; k < sizeof(wanted)/sizeof(*wanted); ++k)
                    if (!strcmp(name, wanted[k]))
                        printf("%s %s %s\n", class_getName(classes[i]), name,
                            method_getTypeEncoding(methods[j]));
            }
            free(methods);
        }
        free(classes);
        return 0;
    }
}
