/*
 * libhakios.brightness.dylib, loaded into backboardd (/redwood/etc/inject.conf): iOS's brightness slider (Control Center,
 * Settings) to the POCO X6 Pro's panel. MIT license.
 *
 * CoreBrightness, in backboardd, is told the brightness the user wants through -[BrightnessSystem setProperty:forKey:]
 * ("DisplayBrightness", 0..1, the slider's own scale) and on an iPhone then sets its backlight's IOKit service; there is
 * none here. The kernel's driver (bsd/dev/hakios.mtkbacklight.c) sends the panel its brightness instead: sysctl
 * kern.hakios.backlight, 1..4095, DCS 0x51. The property is caught on its way in, mapped to the panel's scale and handed to
 * the kernel; the call goes on as it was. The way of it is the OnePlus 6T port's (kiwiiiii-eth/hakios-xnu-kernel, branch
 * fajita, userland/src/inject.c brightness_bridge), written again here for this phone:
 *   - the slider is perceptual and the panel's value linear in light: gamma 2.2, from LEVEL_MIN (15: the darkest the
 *     owner found comfortable, 16 Nov) to LEVEL_MAX (2047: the panel's normal maximum; above is its HDR peak);
 *   - the kernel's send waits for the panel's next blanking (up to a frame): it is made on a queue of its own, the latest
 *     level only, so CoreBrightness's own queue never waits for the panel while the slider is dragged;
 *   - Control Center asks "CBBrightnessControlAvailable" before it lets its slider move: with no backlight there is no
 *     answer, so it is answered yes; and "DisplayBrightness" is answered the level last asked for, or the slider
 *     springs back to what the absent backlight is believed to be.
 * The first calls of every kind are said in the log (stderr), to learn the protocol.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

#define LEVEL_MIN       15
#define LEVEL_MAX       2047
#define EARLY_LINES     24

static char early[EARLY_LINES][256];
static unsigned early_count;

static void
say(const char *format, ...)
{
	char line[256];
	va_list ap;
	int n;

	va_start(ap, format);
	n = vsnprintf(line, sizeof(line), format, ap);
	va_end(ap);
	if (n > (int)sizeof(line) - 1) {
		n = sizeof(line) - 1;
	}
	if (n > 0) {
		write(2, line, (size_t)n);
	}
	/* backboardd's stderr reaches the log only once its Metal plug-in is loaded: the first lines are kept to be said again */
	if (n > 0 && early_count < EARLY_LINES) {
		memcpy(early[early_count], line, (size_t)n < sizeof(early[0]) - 1 ? (size_t)n : sizeof(early[0]) - 1);
		early_count++;
	}
}

static void
replay_early(void)
{
	static bool done;

	if (done) {
		return;
	}
	done = true;
	for (unsigned i = 0; i < early_count; i++) {
		char line[300];
		int n = snprintf(line, sizeof(line), "(early) %s", early[i]);

		if (n > 0) {
			write(2, line, (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
		}
	}
}

static const char *
describe(id object, char *buffer, size_t size)
{
	CFStringRef text;

	buffer[0] = 0;
	if (object == NULL) {
		snprintf(buffer, size, "(nil)");
		return buffer;
	}
	text = CFCopyDescription((CFTypeRef)object);
	if (text != NULL) {
		CFStringGetCString(text, buffer, (CFIndex)size, kCFStringEncodingUTF8);
		CFRelease(text);
	}
	for (char *c = buffer; *c; c++) {
		if (*c == '\n') {
			*c = ' ';
		}
	}
	return buffer;
}

static IMP orig_set[2], orig_copy[2];
/* true in backboardd, where the brightness system is and the panel is driven from; elsewhere (Settings) only answered */
static bool driver;
static atomic_uint said_set, said_copy;
static _Atomic double asked = -1;               /* the last level asked for, 0..1; -1 before any */
static atomic_int wanted = -1, sent_level = -1; /* the panel's levels */
static atomic_bool queued;
static dispatch_queue_t panel_queue;

static double
number_in(CFTypeRef value, bool *found)
{
	double d = 0;

	*found = false;
	if (value == NULL) {
		return 0;
	}
	if (CFGetTypeID(value) == CFNumberGetTypeID()) {
		*found = CFNumberGetValue((CFNumberRef)value, kCFNumberDoubleType, &d);
	} else if (CFGetTypeID(value) == CFBooleanGetTypeID()) {
		d = CFBooleanGetValue((CFBooleanRef)value) ? 1 : 0;
		*found = true;
	} else if (CFGetTypeID(value) == CFStringGetTypeID()) {
		d = CFStringGetDoubleValue((CFStringRef)value);
		*found = true;
	} else if (CFGetTypeID(value) == CFDictionaryGetTypeID()) {
		static const CFStringRef keys[] = { CFSTR("Brightness"), CFSTR("DisplayBrightness"), CFSTR("Value") };

		for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]) && !*found; i++) {
			d = number_in(CFDictionaryGetValue((CFDictionaryRef)value, keys[i]), found);
		}
	}
	return d;
}

/* On panel_queue: the latest level wanted, to the kernel (each send waits for the panel's blanking). */
static void
send_wanted(void *unused)
{
	(void)unused;
	atomic_store(&queued, false);
	int level = atomic_load(&wanted);

	if (level < 0 || level == atomic_load(&sent_level)) {
		return;
	}
	if (sysctlbyname("kern.hakios.backlight", NULL, NULL, &level, sizeof(level)) == 0) {
		atomic_store(&sent_level, level);
	} else {
		static bool told;

		if (!told) {
			told = true;
			say("hakios: brightness: the kernel takes none (kern.hakios.backlight = %d: %s)\n", level, strerror(errno));
		}
	}
}

static void
want(double slider)
{
	int level;

	slider = slider < 0 ? 0 : slider > 1 ? 1 : slider;
	atomic_store(&asked, slider);
	level = LEVEL_MIN + (int)((LEVEL_MAX - LEVEL_MIN) * pow(slider, 2.2) + 0.5);
	atomic_store(&wanted, level);
	if (!atomic_exchange(&queued, true)) {
		dispatch_async_f(panel_queue, NULL, send_wanted);
	}
}

/*
 * Automatic brightness (16 Nov). The front light sensor is the hub's tcs3701_als (AMS), type 5, gain 1: the kernel gives its
 * last reading in lux (sysctl kern.hakios.ambient_light; bsd/dev/hakios.mtk_scp.c turns it on at 5 Hz). While iOS's
 * automatic brightness is on ("DisplayBrightnessAuto", on by default), every AUTO_TICK_MS:
 *   - the reading is smoothed in log10(lux + 1), quicker going brighter than going darker, as iOS does;
 *   - its slider position is AUTO_BASE + AUTO_SLOPE * log10(lux + 1) (dark room ~0.1, indoors 100-300 lux ~0.5, daylight
 *     10000 lux and up 0.9-1), plus the owner's offset;
 *   - the panel follows it in small steps, and Control Center's slider shows where it is (copyPropertyForKey: answers it).
 * Every slider set (Control Center, Settings, CoreBrightness's own fades) is shown at once and holds the automatic one
 * off for USER_WINDOW_S. A set that is final ({Commit = 1}, or a bare number) while the automatic one is on is kept as the
 * owner's offset from the curve -- up to OFFSET_UP brighter or OFFSET_DOWN darker, so a bright light can always brighten
 * the panel (16 Nov: a slider pulled to the bottom had held a flashlight's 4500 lux at a third of the way). It is kept until
 * the owner moves the slider again: it used to fade away over 5 minutes and was capped at 0.20, and the owner saw the
 * panel "go darker and darker by itself" (17 Nov: 0.775 set at 125 lux, the curve 0.454, the panel from 1239 down to 650),
 * back to normal after a lock (iOS sets the slider again) and down again.
 * iOS's dim before the auto-lock ("DisplayBrightnessFactorWithFade" 0.05) is NOT applied: tried 17 Nov, its end did not
 * always come through this way and the panel stayed at 5% while the owner used the phone.
 * Nothing is done while the display is off ("DisplayBrightnessFactor(WithFade)" 0).
 */
#define AUTO_TICK_MS    50      /* twenty steps a second: the panel's level changes smoothly (250 ms steps were seen as jumps) */
#define AUTO_BASE       0.08
#define AUTO_SLOPE      0.20
#define AUTO_UP         0.082   /* the share of the way to a brighter reading taken each tick (0.35 each 250 ms) */
#define AUTO_DOWN       0.021   /* ... to a darker one (0.10 each 250 ms) */
#define AUTO_STEP       0.056   /* the share of the way to the target the panel moves each tick (0.25 each 250 ms) */
#define USER_WINDOW_S   3.0
#define OFFSET_UP       0.45
#define OFFSET_DOWN     0.20

static atomic_bool auto_on = true, display_off;
static _Atomic double interacted_until, user_offset, smoothed = -1, auto_slider = -1, auto_target = -1;
static atomic_uint auto_said;
static dispatch_source_t auto_timer;
static _Atomic double told_system = -1;
static __thread bool in_tell;          /* our own call into CoreBrightness, on this thread: not the owner's */
static _Atomic(id) brightness_system;           /* backboardd's BrightnessSystem, from its first setProperty:forKey: */
static _Atomic(dispatch_queue_t) system_queue;  /* ... and the queue its calls arrive on, where ours are made too */

static int
level_of(double slider)
{
	slider = slider < 0 ? 0 : slider > 1 ? 1 : slider;
	return LEVEL_MIN + (int)((LEVEL_MAX - LEVEL_MIN) * pow(slider, 2.2) + 0.5);
}

/*
 * The automatic level to iOS's brightness system, as Control Center's slider gives it ({Brightness, Commit = 0}), through
 * the original -setProperty:forKey: (not ours: nothing is taken back from it): CoreBrightness keeps it as its brightness and
 * tells its clients, and the sliders in Control Center and Settings follow (16 Nov: they stood still while the panel moved).
 * Made on the queue CoreBrightness's own calls come on, never alongside one of them.
 */
/*
 * A brightness set through -setProperty:forKey: is not sent on to the clients (the one who set it knows): the sliders stood
 * still (16 Nov). CoreBrightness tells them itself, from its display module, as
 *   [module sendNotificationForKey:@"DisplayBrightness" withValue:[module newDisplayBrightnessData]]
 * (CoreBrightness +0xf73ec..0xf741c). That module is found once among the brightness system's objects -- its instance
 * variables, two levels down, arrays and dictionaries included -- by what it answers to, and told the same way.
 */
static id display_module;
static bool module_looked;

static bool
is_module(id object)
{
	Class cls = object ? object_getClass(object) : NULL;

	return cls != NULL && class_respondsToSelector(cls, sel_registerName("newDisplayBrightnessData")) &&
	    class_respondsToSelector(cls, sel_registerName("sendNotificationForKey:withValue:"));
}

static id find_module(id object, int depth);

static id
find_in_collection(CFTypeRef collection, int depth)
{
	CFIndex count;
	const void **items;
	id found = NULL;

	if (CFGetTypeID(collection) == CFArrayGetTypeID()) {
		count = CFArrayGetCount((CFArrayRef)collection);
		items = malloc(sizeof(void *) * (size_t)(count ? count : 1));
		CFArrayGetValues((CFArrayRef)collection, CFRangeMake(0, count), items);
	} else if (CFGetTypeID(collection) == CFDictionaryGetTypeID()) {
		count = CFDictionaryGetCount((CFDictionaryRef)collection);
		items = malloc(sizeof(void *) * (size_t)(count ? count : 1));
		CFDictionaryGetKeysAndValues((CFDictionaryRef)collection, NULL, items);
	} else {
		return NULL;
	}
	for (CFIndex i = 0; i < count && found == NULL; i++) {
		found = find_module((id)items[i], depth);
	}
	free(items);
	return found;
}

static id
find_module(id object, int depth)
{
	Class cls;

	if (object == NULL) {
		return NULL;
	}
	if (is_module(object)) {
		return object;
	}
	if (depth <= 0) {
		return NULL;
	}
	if (CFGetTypeID((CFTypeRef)object) == CFArrayGetTypeID() || CFGetTypeID((CFTypeRef)object) == CFDictionaryGetTypeID()) {
		return find_in_collection((CFTypeRef)object, depth - 1);
	}
	for (cls = object_getClass(object); cls != NULL; cls = class_getSuperclass(cls)) {
		const char *name = class_getName(cls);
		unsigned count = 0;
		Ivar *ivars;

		if (strncmp(name, "NS", 2) == 0 || strncmp(name, "__NS", 4) == 0 || strncmp(name, "OS_", 3) == 0) {
			break;                          /* Foundation's and libdispatch's own: not where a module is kept */
		}
		ivars = class_copyIvarList(cls, &count);
		for (unsigned i = 0; i < count; i++) {
			const char *type = ivar_getTypeEncoding(ivars[i]);

			if (type != NULL && type[0] == '@' && type[1] != '?') {
				id found = find_module(object_getIvar(object, ivars[i]), depth - 1);

				if (found != NULL) {
					say("hakios: brightness: display module %s found in %s.%s\n", class_getName(object_getClass(found)),
					    class_getName(cls), ivar_getName(ivars[i]));
					free(ivars);
					return found;
				}
			}
		}
		free(ivars);
	}
	return NULL;
}

/*
 * The module may be kept where the search above does not reach (16 Nov: "no display module found"). So it is also taken
 * when CoreBrightness itself uses it: the classes of CoreBrightness that define -newDisplayBrightnessData or
 * -sendNotificationForKey:withValue: get a stand-in that notes `self` (when it is such a module) and goes on to the original.
 */
static void
note_module(id self)
{
	if (display_module == NULL && is_module(self)) {
		display_module = self;
		say("hakios: brightness: display module %s taken from its own call\n", class_getName(object_getClass(self)));
	}
}

/*
 * Each class gets a stand-in of its own (a block holding that class's original): a subclass that calls super reaches its
 * superclass's original, never its own again.
 */
static void
catch_module_classes(void)
{
	SEL new_data = sel_registerName("newDisplayBrightnessData"), send = sel_registerName("sendNotificationForKey:withValue:");
	unsigned count = 0, caught = 0;
	const char **names = objc_copyClassNamesForImage("/System/Library/PrivateFrameworks/CoreBrightness.framework/CoreBrightness",
	    &count);

	for (unsigned i = 0; names != NULL && i < count && caught < 16; i++) {
		Class cls = objc_getClass(names[i]);
		unsigned methods = 0;
		Method *list = cls ? class_copyMethodList(cls, &methods) : NULL;

		for (unsigned m = 0; m < methods; m++) {
			SEL selector = method_getName(list[m]);
			IMP original = method_getImplementation(list[m]);

			if (selector == new_data) {
				id (^stand_in)(id) = ^id(id self) {
					note_module(self);
					return ((id (*)(id, SEL))original)(self, selector);
				};

				method_setImplementation(list[m], imp_implementationWithBlock((id)(void *)stand_in));
			} else if (selector == send) {
				void (^stand_in)(id, id, id) = ^void(id self, id key, id value) {
					note_module(self);
					((void (*)(id, SEL, id, id))original)(self, selector, key, value);
				};

				method_setImplementation(list[m], imp_implementationWithBlock((id)(void *)stand_in));
			} else {
				continue;
			}
			caught++;
			say("hakios: brightness: -[%s %s] watched for the display module\n", names[i], sel_getName(selector));
		}
		free(list);
	}
	free(names);
}

/* BLControl delivers the native display callback before notifying the subscribed XPC clients. */
static void
notify_from_system(id system)
{
	SEL notify = sel_registerName("sendNotificationFor:withValue:");
	Class cls = system ? object_getClass(system) : NULL;
	Ivar ivar = cls ? class_getInstanceVariable(cls, "bsi") : NULL;
	const char *type = ivar ? ivar_getTypeEncoding(ivar) : NULL;
	id internal = type && type[0] == '@' ? object_getIvar(system, ivar) : NULL;
	Ivar control_ivar = internal ? class_getInstanceVariable(object_getClass(internal), "bl") : NULL;
	const char *control_type = control_ivar ? ivar_getTypeEncoding(control_ivar) : NULL;
	id control = control_type && control_type[0] == '@' ? object_getIvar(internal, control_ivar) : NULL;
	Method method = control ? class_getInstanceMethod(object_getClass(control), notify) : NULL;
	double level = atomic_load(&told_system);
	if (method == NULL || method_getNumberOfArguments(method) != 4 || !isfinite(level) || level < 0 || level > 1) {
		static bool said;
		if (!said) {
			said = true;
			say("hakios: brightness: native display notifier unavailable\n");
		}
		return;
	}
	char result[8] = {0}, arg[8] = {0};
	method_getReturnType(method, result, sizeof(result));
	for (unsigned i = 2; i < 4; i++) {
		method_getArgumentType(method, i, arg, sizeof(arg));
		if (arg[0] != '@') return;
	}
	if (result[0] != 'v') return;
	float brightness = (float)level;
	CFNumberRef number = CFNumberCreate(NULL, kCFNumberFloatType, &brightness);
	const void *keys[] = {CFSTR("Brightness")}, *values[] = {number};
	CFDictionaryRef data = CFDictionaryCreate(NULL, keys, values, 1,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	((void (*)(id, SEL, id, id))objc_msgSend)(control, notify, (id)CFSTR("DisplayBrightness"), (id)data);
	static unsigned sent;
	if (sent++ < 8)
		say("hakios: brightness: notified native display through %s: Brightness %.4f\n",
		    class_getName(object_getClass(control)), level);
	CFRelease(data);
	CFRelease(number);
}

static void
notify_clients(id system)
{
	id value;

	if (!module_looked) {
		module_looked = true;
		if (display_module == NULL) {
			display_module = find_module(system, 4);
		}
		if (display_module == NULL) {
			say("hakios: brightness: no display module among the brightness system's objects; waiting for its own calls\n");
		}
	}
	if (display_module == NULL) {
		notify_from_system(system);
		return;
	}
	value = ((id (*)(id, SEL))objc_msgSend)(display_module, sel_registerName("newDisplayBrightnessData"));
	if (value != NULL) {
		((void (*)(id, SEL, id, id))objc_msgSend)(display_module, sel_registerName("sendNotificationForKey:withValue:"),
		    (id)CFSTR("DisplayBrightness"), value);
		CFRelease((CFTypeRef)value);
	}
}

static void
tell_system_now(void *context)
{
	id system = atomic_load(&brightness_system);
	double slider = atomic_load(&told_system);
	float value = (float)slider;
	int zero = 0;
	CFNumberRef number, commit;
	CFDictionaryRef dictionary;
	const void *keys[2], *values[2];

	(void)context;
	if (system == NULL || orig_set[1] == NULL || slider < 0) {
		return;
	}
	number = CFNumberCreate(NULL, kCFNumberFloatType, &value);
	commit = CFNumberCreate(NULL, kCFNumberIntType, &zero);
	keys[0] = CFSTR("Brightness");
	keys[1] = CFSTR("Commit");
	values[0] = number;
	values[1] = commit;
	dictionary = CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	in_tell = true;
	((bool (*)(id, SEL, id, id))orig_set[1])(system, sel_registerName("setProperty:forKey:"), (id)dictionary,
	    (id)CFSTR("DisplayBrightness"));
	notify_clients(system);
	in_tell = false;
	CFRelease(dictionary);
	CFRelease(number);
	CFRelease(commit);
}

static void
tell_system(double slider)
{
	dispatch_queue_t queue = atomic_load(&system_queue);

	atomic_store(&told_system, slider);
	if (queue != NULL && atomic_load(&brightness_system) != NULL) {
		dispatch_async_f(queue, NULL, tell_system_now);
	}
}

static void
keep_offset(double slider)
{
	if (atomic_load(&auto_on) && atomic_load(&smoothed) >= 0) {
		double offset = slider - (AUTO_BASE + AUTO_SLOPE * atomic_load(&smoothed));

		offset = offset < -OFFSET_DOWN ? -OFFSET_DOWN : offset > OFFSET_UP ? OFFSET_UP : offset;
		atomic_store(&user_offset, offset);
		say("hakios: brightness: the owner's slider %.3f kept (offset %+.3f from the automatic curve)\n", slider, offset);
	}
}

/*
 * (17 Nov) Control Center's slider sends only {Commit = 0}, never a final one (24 of 24 in a run), so the owner's choice was
 * never kept and the automatic level took the panel back 3 s later. A slider that has stayed still for SETTLE_MS counts as
 * final.
 */
#define SETTLE_MS 800
static atomic_uint settle_generation;
static _Atomic double settle_slider;

static void
settle(void *context)
{
	if ((unsigned)(uintptr_t)context == atomic_load(&settle_generation)) {
		keep_offset(atomic_load(&settle_slider));
	}
}

static void
brightness_asked(double slider, bool final)
{
	slider = slider < 0 ? 0 : slider > 1 ? 1 : slider;
	atomic_store(&interacted_until, CFAbsoluteTimeGetCurrent() + USER_WINDOW_S);
	want(slider);
	atomic_store(&auto_slider, slider);
	unsigned generation = atomic_fetch_add(&settle_generation, 1) + 1;
	if (final) {
		keep_offset(slider);
	} else if (panel_queue != NULL) {
		atomic_store(&settle_slider, slider);
		dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, SETTLE_MS * NSEC_PER_MSEC), panel_queue,
		    (void *)(uintptr_t)generation, settle);
	}
}

static void
auto_tick(void *unused)
{
	int lux = -1;
	size_t size = sizeof(lux);
	double reading, s, target, current;

	(void)unused;
	if (!atomic_load(&auto_on) || atomic_load(&display_off) ||
	    CFAbsoluteTimeGetCurrent() < atomic_load(&interacted_until)) {
		return;
	}
	if (sysctlbyname("kern.hakios.ambient_light", &lux, &size, NULL, 0) != 0 || lux < 0) {
		return;
	}
	reading = log10((double)lux + 1);
	s = atomic_load(&smoothed);
	s = s < 0 ? reading : s + (reading > s ? AUTO_UP : AUTO_DOWN) * (reading - s);
	atomic_store(&smoothed, s);
	target = AUTO_BASE + AUTO_SLOPE * s + atomic_load(&user_offset);
	target = target < 0 ? 0 : target > 1 ? 1 : target;
	atomic_store(&auto_target, target);
	current = atomic_load(&auto_slider);
	current = current < 0 ? target : current + AUTO_STEP * (target - current);
	if (fabs(target - current) < 0.002) {
		current = target;
	}
	atomic_store(&auto_slider, current);
	if (level_of(current) != atomic_load(&wanted)) {
		want(current);                          /* the panel: every level on the way, twenty times a second */
		replay_early();
		if (atomic_fetch_add(&auto_said, 1) < 30) {
			say("hakios: brightness: auto %d lux -> slider %.3f (target %.3f, offset %+.3f), panel %d\n", lux, current,
			    target, atomic_load(&user_offset), atomic_load(&wanted));
		}
	}
	/* Publish each actual panel step: batching at 250 ms and waiting for a 1% slider delta made the UI jump.
	 * Use panel quantization to avoid notifications when the physical brightness has stopped changing. */
	double told = atomic_load(&told_system);
	if (told < 0 || level_of(current) != level_of(told)) {
		tell_system(current);
	}
}

static bool
set_property(id self, SEL selector, id value, id key, unsigned which)
{
	char name[64] = { 0 }, text[160];

	if (key != NULL && CFGetTypeID((CFTypeRef)key) == CFStringGetTypeID()) {
		CFStringGetCString((CFStringRef)key, name, sizeof(name), kCFStringEncodingUTF8);
	}
	if (atomic_fetch_add(&said_set, 1) < 40) {
		say("hakios: brightness: %s set %s = %s\n", which ? "BrightnessSystem" : "BrightnessSystemClient", name,
		    describe(value, text, sizeof(text)));
	}
	if (driver && which == 1 && !in_tell && atomic_load(&brightness_system) == NULL) {
		/* the brightness system, and the queue its calls come on: ours to it are made there */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		dispatch_queue_t queue = dispatch_get_current_queue();
#pragma clang diagnostic pop
		dispatch_retain(queue);
		atomic_store(&system_queue, queue);
		atomic_store(&brightness_system, self);
		say("hakios: brightness: the brightness system %p, its calls on queue \"%s\"\n", (void *)self, dispatch_queue_get_label(queue));
	}
	if (!driver || in_tell) {
		/* a client's set goes to backboardd, which acts on it there; our own goes through as it is */
	} else if (strcmp(name, "DisplayBrightness") == 0) {
		bool found, final = true;
		double slider = number_in((CFTypeRef)value, &found);

		if (value != NULL && CFGetTypeID((CFTypeRef)value) == CFDictionaryGetTypeID()) {
			bool has;
			double commit = number_in(CFDictionaryGetValue((CFDictionaryRef)value, CFSTR("Commit")), &has);

			final = !has || commit != 0;
		}
		if (found) {
			brightness_asked(slider, final);
		}
	} else if (strcmp(name, "DisplayBrightnessAuto") == 0 && value != NULL) {
		bool on = CFGetTypeID((CFTypeRef)value) == CFBooleanGetTypeID() ? CFBooleanGetValue((CFBooleanRef)value) : true;

		if (CFGetTypeID((CFTypeRef)value) == CFNumberGetTypeID()) {
			bool found;

			on = number_in((CFTypeRef)value, &found) != 0;
		}
		if (on != atomic_load(&auto_on)) {
			say("hakios: brightness: automatic brightness %s\n", on ? "on" : "off");
		}
		atomic_store(&auto_on, on);
	} else if (strcmp(name, "UserInteractedWithUI") == 0) {
		atomic_store(&interacted_until, CFAbsoluteTimeGetCurrent() + USER_WINDOW_S);
	} else if ((strcmp(name, "DisplayBrightnessFactor") == 0 || strcmp(name, "DisplayBrightnessFactorWithFade") == 0) &&
	    value != NULL) {
		/* at start: Factor 0, then FactorWithFade 1 with the display on (16 Nov's log): whichever came last says */
		bool found;
		double factor = number_in((CFTypeRef)value, &found);

		if (found) {
			atomic_store(&display_off, factor <= 0);
		}
	}
	return ((bool (*)(id, SEL, id, id))orig_set[which])(self, selector, value, key);
}

static bool set_client(id self, SEL s, id v, id k) { return set_property(self, s, v, k, 0); }
static bool set_system(id self, SEL s, id v, id k) { return set_property(self, s, v, k, 1); }

static id
copy_property(id self, SEL selector, id key, unsigned which)
{
	id answer = ((id (*)(id, SEL, id))orig_copy[which])(self, selector, key);
	char name[64] = { 0 }, text[160];
	double level = atomic_load(&asked);

	if (key != NULL && CFGetTypeID((CFTypeRef)key) == CFStringGetTypeID()) {
		CFStringGetCString((CFStringRef)key, name, sizeof(name), kCFStringEncodingUTF8);
	}
	if (atomic_fetch_add(&said_copy, 1) < (driver ? 30u : 80u)) {
		say("hakios: brightness: %s gives %s = %s\n", which ? "BrightnessSystem" : "BrightnessSystemClient", name,
		    describe(answer, text, sizeof(text)));
	}
	if (answer == NULL && (strcmp(name, "CBBrightnessControlAvailable") == 0 || strcmp(name, "CBAutoBrightnessAvailable") == 0 ||
	    strcmp(name, "ALSServiceReady") == 0 || strcmp(name, "ALSSAvailable") == 0)) {
		/* the brightness control, and since 16 Nov the light sensor (the kernel's tcs3701 readings): Settings shows its
		 * automatic brightness switch only for a device that has one */
		return (id)CFRetain(kCFBooleanTrue);
	}
	if (level >= 0 && strcmp(name, "DisplayBrightness") == 0) {
		CFNumberRef number = CFNumberCreate(NULL, kCFNumberDoubleType, &level);

		if (answer == NULL) {
			const void *keys[] = {CFSTR("Brightness")}, *values[] = {number};
			answer = (id)CFDictionaryCreate(NULL, keys, values, 1,
			    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
			CFRelease(number);
		} else if (CFGetTypeID((CFTypeRef)answer) == CFNumberGetTypeID()) {
			CFRelease((CFTypeRef)answer);
			answer = (id)number;
		} else if (CFGetTypeID((CFTypeRef)answer) == CFDictionaryGetTypeID()) {
			CFMutableDictionaryRef copy = CFDictionaryCreateMutableCopy(NULL, 0, (CFDictionaryRef)answer);

			CFDictionarySetValue(copy, CFSTR("Brightness"), number);
			CFRelease(number);
			CFRelease((CFTypeRef)answer);
			answer = (id)copy;
		} else {
			CFRelease(number);
		}
	}
	return answer;
}

static id copy_client(id self, SEL s, id k) { return copy_property(self, s, k, 0); }
static id copy_system(id self, SEL s, id k) { return copy_property(self, s, k, 1); }

static IMP orig_copy_internal;
static id
copy_internal(id self, SEL selector, id key, id client)
{
	id answer = ((id (*)(id, SEL, id, id))orig_copy_internal)(self, selector, key, client);
	double level = atomic_load(&asked);
	if (key == NULL || !isfinite(level) || level < 0 || level > 1 ||
	    CFGetTypeID((CFTypeRef)key) != CFStringGetTypeID() || !CFEqual((CFTypeRef)key, CFSTR("DisplayBrightness")))
		return answer;
	CFNumberRef number = CFNumberCreate(NULL, kCFNumberDoubleType, &level);
	CFMutableDictionaryRef data = answer && CFGetTypeID((CFTypeRef)answer) == CFDictionaryGetTypeID()
	    ? CFDictionaryCreateMutableCopy(NULL, 0, (CFDictionaryRef)answer)
	    : CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionarySetValue(data, CFSTR("Brightness"), number);
	CFRelease(number);
	if (answer) CFRelease((CFTypeRef)answer);
	return (id)data;
}

static void
catch_classes(void *unused)
{
	static const char *const classes[2] = { "BrightnessSystemClient", "BrightnessSystem" };
	static const IMP setters[2] = { (IMP)set_client, (IMP)set_system };
	static const IMP getters[2] = { (IMP)copy_client, (IMP)copy_system };
	bool done[2] = { false, false };

	(void)unused;
	/* CoreBrightness is loaded a moment after backboardd starts: look for its classes for a minute */
	for (int tries = 0; tries < 120 && !(done[0] && done[1]); tries++) {
		for (unsigned i = 0; i < 2; i++) {
			Class cls = done[i] ? NULL : objc_getClass(classes[i]);
			Method set = cls ? class_getInstanceMethod(cls, sel_registerName("setProperty:forKey:")) : NULL;

			if (set != NULL) {
				Method copy = class_getInstanceMethod(cls, sel_registerName("copyPropertyForKey:"));

				orig_set[i] = method_setImplementation(set, setters[i]);
				if (copy != NULL) {
					orig_copy[i] = method_setImplementation(copy, getters[i]);
				}
				done[i] = true;
				say("hakios: brightness: -[%s setProperty:forKey:] caught%s\n", classes[i],
				    copy != NULL ? ", and -copyPropertyForKey:" : "");
			}
		}
		usleep(500000);
	}
	if (!done[0] && !done[1]) {
		say("hakios: brightness: no brightness system found\n");
	} else if (driver) {
		Class internal = objc_getClass("BrightnessSystemInternal");
		Method copy = internal ? class_getInstanceMethod(internal, sel_registerName("copyPropertyForKey:client:")) : NULL;
		if (copy && method_getNumberOfArguments(copy) == 4) {
			orig_copy_internal = method_setImplementation(copy, (IMP)copy_internal);
			say("hakios: brightness: internal XPC brightness queries caught\n");
		}
		catch_module_classes();
	}
}

__attribute__((constructor))
static void
brightness_start(void)
{
	driver = strcmp(getprogname(), "backboardd") == 0;
	say("hakios: brightness: loaded in %s (%s)\n", getprogname(), driver ? "drives the panel" : "answers only");
	dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), NULL, catch_classes);
	if (!driver) {
		return;
	}
	panel_queue = dispatch_queue_create("hakios.brightness.panel", DISPATCH_QUEUE_SERIAL);
	auto_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
	if (auto_timer != NULL) {
		dispatch_source_set_timer(auto_timer, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC),
		    AUTO_TICK_MS * NSEC_PER_MSEC, 10 * NSEC_PER_MSEC);
		dispatch_set_context(auto_timer, NULL);
		dispatch_source_set_event_handler_f(auto_timer, auto_tick);
		dispatch_resume(auto_timer);
	}
}
