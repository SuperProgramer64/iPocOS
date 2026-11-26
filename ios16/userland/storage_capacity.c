/* Supply StorageData with the mounted HFS data volume's measured capacity. */
#include <mach-o/dyld.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/sysctl.h>
#include <unistd.h>

extern const void *_dyld_get_shared_cache_range(size_t *);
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
		if (total != measured_total) {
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

static Method storage_method(const char *class_name, const char *selector,
    const char *encoding, uintptr_t address)
{
	Class cls = objc_getClass(class_name);
	if (!cls)
		return NULL;
	size_t cache_length = 0;
	uintptr_t base = (uintptr_t)_dyld_get_shared_cache_range(&cache_length);
	uintptr_t offset = address - 0x180000000ull;
	if (!base || cache_length <= offset)
		return NULL;
	Method method = class_getInstanceMethod(cls, sel_registerName(selector));
	if (!method || strcmp(method_getTypeEncoding(method), encoding) != 0 ||
	    (uintptr_t)method_getImplementation(method) != base + offset)
		return NULL;
	return method;
}

static void image_added(const struct mach_header *header, intptr_t slide)
{
	(void)header;
	(void)slide;
	/* Verified against the 20H392 shared cache. */
	if (!original_space) {
		Method method = storage_method("STStorageSpace", "initWithTotal:free:purgeable:",
		    "@40@0:8q16q24q32", 0x1e9b6d480ull);
		if (method) {
			original_space = (void *)method_getImplementation(method);
			method_setImplementation(method, (IMP)storage_space);
		}
	}
	if (!original_device_size) {
		Method method = storage_method("STStorageDiskMonitor", "deviceSize",
		    "q16@0:8", 0x1e9b6ca10ull);
		if (method) {
			original_device_size = (void *)method_getImplementation(method);
			method_setImplementation(method, (IMP)device_size);
		}
	}
}

__attribute__((constructor)) static void install(void)
{
	if (strcmp(getprogname(), "Preferences") == 0)
		_dyld_register_func_for_add_image(image_added);
}
