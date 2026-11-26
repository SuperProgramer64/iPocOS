#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <ptrauth.h>
#include <stdio.h>

int main(void)
{
    @autoreleasepool {
        const char *image = "/System/Library/PrivateFrameworks/PowerlogLiteOperators.framework/PowerlogLiteOperators";
        if (!dlopen(image, RTLD_LAZY | RTLD_LOCAL)) {
            fprintf(stderr, "Powerlog image: %s\n", dlerror());
            return 1;
        }
        unsigned count = 0;
        const char **names = objc_copyClassNamesForImage(image, &count);
        int found = 0;
        for (unsigned i = 0; i < count; ++i) {
            Class current = objc_getClass(names[i]);
            for (unsigned meta = 0; meta < 2 && current; ++meta, current = object_getClass(current)) {
                unsigned total = 0;
                Method *methods = class_copyMethodList(current, &total);
                for (unsigned j = 0; j < total; ++j) {
                    const void *imp = ptrauth_strip((const void *)method_getImplementation(methods[j]), ptrauth_key_function_pointer);
                    Dl_info info;
                    if (!dladdr(imp, &info) || !info.dli_fbase)
                        continue;
                    uintptr_t offset = (uintptr_t)imp - (uintptr_t)info.dli_fbase;
                    if (offset == 0x105a2c || offset == 0x2eb64) {
                        printf("%s %c[%s %s] %s offset=%#lx\n", info.dli_fname,
                            meta ? '+' : '-', names[i], sel_getName(method_getName(methods[j])),
                            method_getTypeEncoding(methods[j]), (unsigned long)offset);
                        found++;
                    }
                }
                free(methods);
            }
        }
        free(names);
        return !found;
    }
}
