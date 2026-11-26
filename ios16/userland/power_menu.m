/* Use the ordinary shutdown menu's native backdrop for the remote SOS scene. */
#import <UIKit/UIKit.h>
#include <mach-o/dyld.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>

extern const void *_dyld_get_shared_cache_range(size_t *);

static void (*native_present)(id, SEL);
static void (*original_overlay_layout)(id, SEL);
static void (*original_track_layout)(id, SEL);
static void (*original_sos_appear)(id, SEL, BOOL);
static void (*original_sos_disappear)(id, SEL, BOOL);
static BOOL sos_visible;
static __weak UIView *old_wallpaper;
static BOOL old_wallpaper_hidden;
static __weak UIVisualEffectView *native_blur;

static void note(const char *line)
{
	sysctlbyname("kern.hakios.say", NULL, NULL, (void *)line, strlen(line));
}

static BOOL is_class(id object, const char *name)
{
	return object && strcmp(object_getClassName(object), name) == 0;
}

static UIView *wallpaper_in(UIView *view, unsigned depth)
{
	if (depth > 8)
		return nil;
	if (is_class(view, "SBApplicationSceneBackgroundView")) {
		for (UIView *child in view.subviews)
			if (is_class(child, "SBWallpaperEffectView"))
				return child;
	}
	for (UIView *child in view.subviews) {
		UIView *wallpaper = wallpaper_in(child, depth + 1);
		if (wallpaper)
			return wallpaper;
	}
	return nil;
}

static void restore_backdrop(void)
{
	[native_blur removeFromSuperview];
	old_wallpaper.hidden = old_wallpaper_hidden;
	native_blur = nil;
	old_wallpaper = nil;
}

static void repair_backdrop(UIView *root)
{
	if (!sos_visible || !root || native_blur.superview)
		return;
	UIView *wallpaper = wallpaper_in(root, 0);
	if (!wallpaper.superview)
		return;
	UIVisualEffectView *blur = [[UIVisualEffectView alloc] initWithEffect:
	    [UIBlurEffect effectWithStyle:UIBlurEffectStyleDark]];
	blur.frame = wallpaper.frame;
	blur.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
	blur.userInteractionEnabled = NO;
	old_wallpaper = wallpaper;
	old_wallpaper_hidden = wallpaper.hidden;
	[wallpaper.superview insertSubview:blur belowSubview:wallpaper];
	wallpaper.hidden = YES;
	native_blur = blur;
	note("hakios power menu: native blur replaced the remote SOS wallpaper replica");
}

static void overlay_layout(UIViewController *self, SEL selector)
{
	original_overlay_layout(self, selector);
	repair_backdrop(self.view);
}

static void sos_appear(id self, SEL selector, BOOL animated)
{
	original_sos_appear(self, selector, animated);
	notify_post("com.hakios.sos.visible");
}

static void sos_disappear(id self, SEL selector, BOOL animated)
{
	original_sos_disappear(self, selector, animated);
	notify_post("com.hakios.sos.hidden");
}

static void track_layout(UIView *self, SEL selector)
{
	original_track_layout(self, selector);
	if ([[self.layer.compositingFilter description] isEqualToString:@"colorDodgeBlendMode"]) {
		self.layer.compositingFilter = nil;
		note("hakios power menu: the native slider track uses source-over blending");
	}
}

static IMP checked_method(const char *cls, SEL selector, const char *type, uintptr_t address)
{
	size_t length = 0;
	uintptr_t base = (uintptr_t)_dyld_get_shared_cache_range(&length);
	uintptr_t offset = address - 0x180000000ull;
	Method method = class_getInstanceMethod(objc_getClass(cls), selector);
	if (base && method && length > offset && strcmp(method_getTypeEncoding(method), type) == 0 &&
	    (uintptr_t)method_getImplementation(method) == base + offset)
		return method_getImplementation(method);
	return NULL;
}

static IMP replace_own(Class cls, SEL selector, const char *type, IMP replacement)
{
	Method method = class_getInstanceMethod(cls, selector);
	if (!method || strcmp(method_getTypeEncoding(method), type) != 0)
		return NULL;
	IMP original = method_getImplementation(method);
	class_replaceMethod(cls, selector, replacement, type);
	return original;
}

static void install(const struct mach_header *header, intptr_t slide)
{
	(void)header;
	(void)slide;
	if (strcmp(getprogname(), "SpringBoard") == 0) {
		if (!native_present)
			native_present = (void *)checked_method("SBMainWorkspace",
			    sel_registerName("presentPowerDownTransientOverlay"), "v16@0:8", 0x1c58a5294ull);
		if (!original_overlay_layout) {
			SEL layout = @selector(viewDidLayoutSubviews);
			original_overlay_layout = (void *)checked_method("SBInCallTransientOverlayViewController",
			    layout, "v16@0:8", 0x1c5ae6420ull);
			if (original_overlay_layout)
				class_replaceMethod(objc_getClass("SBInCallTransientOverlayViewController"),
				    layout, (IMP)overlay_layout, "v16@0:8");
		}
	} else if (strcmp(getprogname(), "InCallService") == 0) {
		Class sos = objc_getClass("PHSOSViewController");
		if (!original_sos_appear)
			original_sos_appear = (void *)replace_own(sos, @selector(viewWillAppear:), "v20@0:8B16", (IMP)sos_appear);
		if (!original_sos_disappear)
			original_sos_disappear = (void *)replace_own(sos, @selector(viewDidDisappear:), "v20@0:8B16", (IMP)sos_disappear);
		if (!original_track_layout)
			original_track_layout = (void *)replace_own(objc_getClass("PHActionSliderTrackComponentView"),
			    @selector(layoutSubviews), "v16@0:8", (IMP)track_layout);
	}
}

__attribute__((constructor)) static void start(void)
{
	_dyld_register_func_for_add_image(install);
	if (strcmp(getprogname(), "SpringBoard") != 0)
		return;
	int token;
	notify_register_dispatch("com.hakios.sos.visible", &token, dispatch_get_main_queue(), ^(int event) {
		(void)event;
		sos_visible = YES;
		NSArray *windows = ((id (*)(id, SEL))objc_msgSend)(UIApplication.sharedApplication,
		    sel_registerName("windows"));
		for (UIWindow *window in windows)
			if (!window.hidden && is_class(window, "SBTransientOverlayWindow"))
				repair_backdrop(window);
	});
	notify_register_dispatch("com.hakios.sos.hidden", &token, dispatch_get_main_queue(), ^(int event) {
		(void)event;
		sos_visible = NO;
		restore_backdrop();
	});
	notify_register_dispatch("com.hakios.power-menu", &token, dispatch_get_main_queue(), ^(int event) {
		(void)event;
		Class cls = objc_getClass("SBMainWorkspace");
		id workspace = ((id (*)(id, SEL))objc_msgSend)(cls, sel_registerName("sharedInstance"));
		if (native_present && workspace)
			native_present(workspace, sel_registerName("presentPowerDownTransientOverlay"));
	});
}
