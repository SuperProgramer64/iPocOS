/* Supply StorageData with the mounted HFS data volume's measured capacity. */
#include <mach-o/dyld.h>
#include <dlfcn.h>
#include <ptrauth.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/sysctl.h>
#include <unistd.h>

static id (*original_space)(id, SEL, int64_t, int64_t, int64_t);
static int64_t (*original_device_size)(id, SEL);

static int data_space(int64_t *total, int64_t *available)
{
	struct statfs fs;
	if (!(statfs("/private/var/mobile", &fs) == 0 &&
	    strcmp(fs.f_mntonname, "/private/var") == 0 &&
	    strcmp(fs.f_mntfromname, "/dev/ufsvar") == 0 &&
	    strcmp(fs.f_fstypename, "hfs") == 0 && !(fs.f_flags & MNT_RDONLY) &&
	    fs.f_bsize && fs.f_blocks <= INT64_MAX / fs.f_bsize &&
	    fs.f_bavail <= fs.f_blocks))
		return 0;
	*total = (int64_t)fs.f_blocks * fs.f_bsize;
	*available = (int64_t)fs.f_bavail * fs.f_bsize;
	return 1;
}

static id storage_space(id self, SEL selector, int64_t total, int64_t free, int64_t purgeable)
{
	int64_t measured_total, measured_free;
	if (data_space(&measured_total, &measured_free)) {
		static int logged;
		if (!__atomic_exchange_n(&logged, 1, __ATOMIC_RELAXED)) {
			char log[160];
			snprintf(log, sizeof(log), "hakios storage: StorageData total %lld -> %lld, available %lld (/dev/ufsvar)",
			    total, measured_total, measured_free);
			sysctlbyname("kern.hakios.say", NULL, NULL, log, strlen(log));
		}
		if (total != measured_total || free < 0 || free > total) {
			total = measured_total;
			free = measured_free;
			purgeable = 0;
		}
	}
	return original_space(self, selector, total, free, purgeable);
}

static int64_t device_size(id self, SEL selector)
{
	int64_t measured_total, measured_free;
	if (!data_space(&measured_total, &measured_free))
		return original_device_size(self, selector);
	static int logged;
	if (!__atomic_exchange_n(&logged, 1, __ATOMIC_RELAXED)) {
		char log[128];
		snprintf(log, sizeof(log), "hakios storage: deviceSize %lld -> %lld",
		    original_device_size(self, selector), measured_total);
		sysctlbyname("kern.hakios.say", NULL, NULL, log, strlen(log));
	}
	return measured_total;
}

static Method storage_method(const char *class_name, const char *selector, const char *encoding)
{
    Class cls = objc_getClass(class_name);
    Method method = cls ? class_getInstanceMethod(cls, sel_registerName(selector)) : NULL;
    if (!method || strcmp(method_getTypeEncoding(method), encoding) != 0)
        return NULL;
    const void *implementation = ptrauth_strip((const void *)method_getImplementation(method),
        ptrauth_key_function_pointer);
    Dl_info info;
    if (!dladdr(implementation, &info) || !info.dli_fname ||
        !strstr(info.dli_fname, "/StorageData.framework/"))
        return NULL;
    return method;
}

static void image_added(const struct mach_header *header, intptr_t slide)
{
	(void)header;
	(void)slide;
	/* Match the iOS 18 class ABI and framework owner. */
	if (!original_space) {
		Method method = storage_method("STStorageSpace", "initWithTotal:free:purgeable:",
		    "@40@0:8q16q24q32");
		if (method) {
			original_space = (void *)method_getImplementation(method);
			method_setImplementation(method, (IMP)storage_space);
		}
	}
	if (!original_device_size) {
		Method method = storage_method("STStorageDiskMonitor", "deviceSize",
		    "q16@0:8");
		if (method) {
			original_device_size = (void *)method_getImplementation(method);
			method_setImplementation(method, (IMP)device_size);
		}
	}
}

#ifndef STORAGE18_PROBE
__attribute__((constructor)) static void install(void)
{
	if (strcmp(getprogname(), "Preferences"))
        return;
    char version[24];
    size_t length = sizeof(version);
    if (!sysctlbyname("kern.osversion", version, &length, NULL, 0) && !strcmp(version, "22G100"))
        _dyld_register_func_for_add_image(image_added);
}

#else
int main(void)
{
    const char *framework = "/System/Library/PrivateFrameworks/StorageData.framework/StorageData";
    if (!dlopen(framework, RTLD_LAZY | RTLD_LOCAL)) {
        fprintf(stderr, "StorageData: %s\n", dlerror());
        return 1;
    }
    int64_t total, available;
    if (!data_space(&total, &available))
        return 1;
    image_added(NULL, 0);
    printf("Data total=%lld free=%lld storage_space=%d device_size=%d\n",
        total, available, original_space != NULL, original_device_size != NULL);
    return !original_space || !original_device_size;
}
#endif
