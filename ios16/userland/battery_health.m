/* Keep the native capacity section, backed by the phone's learned gauge data. */
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>
#include <sys/sysctl.h>
#include "battery_health_core.h"

static id (*original_specifiers)(id, SEL);
static void (*original_appear)(id, SEL, BOOL);

static void note(const char *message)
{
	sysctlbyname("kern.hakios.say", NULL, NULL, (void *)message, strlen(message));
}

static int reading(const char *name)
{
	int result = -1;
	size_t length = sizeof(result);
	return sysctlbyname(name, &result, &length, NULL, 0) == 0 ? result : -1;
}

static id native_specifiers(id self, SEL selector)
{
	int full = reading("kern.hakios.battery_full_uah");
	int design = reading("kern.hakios.battery_design_uah");
	int capacity = hakios_battery_health_percent(full, design);
	if (capacity < 0 || reading("kern.hakios.battery_from_mtk") != 1 ||
	    reading("kern.hakios.mtk_battery_error") != 0)
		return original_specifiers(self, selector);
	note("hakios battery health: native capacity section uses the measured gauge capacities");
	SEL set_capacity = sel_registerName("setMaximumCapacityPercent:");
	SEL native_group = sel_registerName("chargeCapacityGroupSpecifier");
	if (![self respondsToSelector:set_capacity] || ![self respondsToSelector:native_group])
		return original_specifiers(self, selector);
	((void (*)(id, SEL, int))objc_msgSend)(self, set_capacity, capacity);
	id group = ((id (*)(id, SEL))objc_msgSend)(self, native_group);
	if (![group isKindOfClass:NSArray.class])
		return original_specifiers(self, selector);
	NSMutableArray *specifiers = [group mutableCopy];
	BOOL spanish = [NSLocale.preferredLanguages.firstObject hasPrefix:@"es"];
	Class cls = NSClassFromString(@"PSSpecifier");
	id details = ((id (*)(id, SEL, id))objc_msgSend)(cls, sel_registerName("groupSpecifierWithName:"), nil);
	int cycles = reading("kern.hakios.battery_cycles");
	NSString *text = spanish ?
	    [NSString stringWithFormat:@"Capacidad de carga completa: %d mAh. Capacidad de diseño: %d mAh. Ciclos: %@.\n\nLa capacidad máxima se calcula con los datos informados por la batería. La evaluación de rendimiento máximo y la recarga optimizada no están disponibles.",
	        full / 1000, design / 1000, cycles >= 0 ? @(cycles).stringValue : @"—"] :
	    [NSString stringWithFormat:@"Full charge capacity: %d mAh. Design capacity: %d mAh. Cycles: %@.\n\nMaximum capacity is calculated from the battery's reported values. Peak performance assessment and optimized charging are unavailable.",
	        full / 1000, design / 1000, cycles >= 0 ? @(cycles).stringValue : @"—"];
	if ([details respondsToSelector:sel_registerName("setProperty:forKey:")]) {
		((void (*)(id, SEL, id, id))objc_msgSend)(details, sel_registerName("setProperty:forKey:"), text, @"footerText");
		[specifiers addObject:details];
	}
	/* PSListController's table data source reads this inherited strong ivar.
	 * Returning an array alone leaves the table empty after reloadSpecifiers. */
	Ivar cached = class_getInstanceVariable(object_getClass(self), "_specifiers");
	if (!cached)
		return original_specifiers(self, selector);
	object_setIvar(self, cached, specifiers);
	return specifiers;
}

static void appeared(id self, SEL selector, BOOL animated)
{
	original_appear(self, selector, animated);
	if (reading("kern.hakios.battery_from_mtk") != 1 || reading("kern.hakios.mtk_battery_error") != 0)
		return;
	if ([self respondsToSelector:sel_registerName("clearSpinner")])
		((void (*)(id, SEL))objc_msgSend)(self, sel_registerName("clearSpinner"));
	if ([self respondsToSelector:sel_registerName("reloadSpecifiers")])
		((void (*)(id, SEL))objc_msgSend)(self, sel_registerName("reloadSpecifiers"));
}

static void install(const struct mach_header *header, intptr_t slide)
{
	(void)header;
	(void)slide;
	if (original_specifiers || strcmp(getprogname(), "Preferences") != 0)
		return;
	Class cls = NSClassFromString(@"BatteryHealthUIController");
	Method method = class_getInstanceMethod(cls, sel_registerName("specifiers"));
	if (!method || strcmp(method_getTypeEncoding(method), "@16@0:8") != 0 ||
	    !class_getInstanceVariable(cls, "_specifiers"))
		return;
	IMP original = method_getImplementation(method);
	Dl_info info = {0};
	if (!dladdr((void *)original, &info) || !info.dli_fname ||
	    !strstr(info.dli_fname, "/BatteryUsageUI.bundle/BatteryUsageUI") ||
	    (uintptr_t)original - (uintptr_t)info.dli_fbase != 0x1527c) {
		char line[256];
		snprintf(line, sizeof(line), "hakios battery health: controller guard rejected %s offset %llx",
		    info.dli_fname ?: "?", (unsigned long long)((uintptr_t)original - (uintptr_t)info.dli_fbase));
		note(line);
		return;
	}
	original_specifiers = (void *)original;
	method_setImplementation(method, (IMP)native_specifiers);
	SEL appear = sel_registerName("viewDidAppear:");
	Method appear_method = class_getInstanceMethod(cls, appear);
	if (appear_method && strcmp(method_getTypeEncoding(appear_method), "v20@0:8B16") == 0) {
		original_appear = (void *)method_getImplementation(appear_method);
		class_replaceMethod(cls, appear, (IMP)appeared, method_getTypeEncoding(appear_method));
	}
	note("hakios battery health: native controller connected");
}

__attribute__((constructor)) static void start(void)
{
	note("hakios battery health: adapter loaded");
	_dyld_register_func_for_add_image(install);
	[NSNotificationCenter.defaultCenter addObserverForName:NSBundleDidLoadNotification object:nil
	    queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification) {
		(void)notification;
		install(NULL, 0);
	}];
	int token;
	notify_register_dispatch("com.hakios.battery-health-refresh", &token, dispatch_get_main_queue(), ^(int event) {
		(void)event;
		install(NULL, 0);
	});
}
