/* Save screenshots through SpringBoard's existing PhotoKit access. */
#import <Photos/Photos.h>
#import <UIKit/UIKit.h>
#include <mach-o/dyld.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <sys/sysctl.h>

extern CFDataRef hakios_capture_jpeg(void);
extern const void *_dyld_get_shared_cache_range(size_t *);
static unsigned native_captures;
static id (*original_capture_screen)(id, SEL, UIScreen *, id);
static id (*original_main_capture)(id, SEL);
static void (*original_take_screenshot)(id, SEL, id, id);
static void present_capture(UIImage *image);

@interface NSObject (HakiOSScreenshotResult)
- (UIImage *)image;
- (void)setImage:(UIImage *)image;
- (void)setFailureReasonIfImageIsNil:(id)reason;
- (void)setOptions:(id)options;
- (void)server:(id)server handleRequest:(id)request withCompletion:(void (^)(void))completion;
@end

static bool capture_count(unsigned *count)
{
	size_t size = sizeof(*count);
	return sysctlbyname("kern.hakios.capture_requests", count, &size, NULL, 0) == 0;
}

static void log_capture(NSString *message)
{
	const char *line = message.UTF8String;
	sysctlbyname("kern.hakios.say", NULL, NULL, (void *)line, strlen(line));
}

static UIImage *presented_image(void)
{
	NSData *jpeg = CFBridgingRelease(hakios_capture_jpeg());
	return jpeg.length ? [UIImage imageWithData:jpeg scale:UIScreen.mainScreen.scale] : nil;
}

static id main_capture(id self, SEL selector)
{
	UIImage *image = presented_image();
	if (!image)
		return original_main_capture(self, selector);
	__atomic_add_fetch(&native_captures, 1, __ATOMIC_RELAXED);
	log_capture(@"hakios screenshot: native main-screen provider returned the presented image");
	return image;
}

static void take_screenshot(id self, SEL selector, id options, id presentation)
{
	UIImage *image = presented_image();
	unsigned captured = __atomic_load_n(&native_captures, __ATOMIC_RELAXED);
	original_take_screenshot(self, selector, options, presentation);
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
		if (__atomic_load_n(&native_captures, __ATOMIC_RELAXED) == captured)
			present_capture(image);
	});
}

static id capture_screen(id self, SEL selector, UIScreen *screen, id options)
{
	id result = original_capture_screen(self, selector, screen, options);
	if (screen != [UIScreen mainScreen])
		return result;
	__atomic_add_fetch(&native_captures, 1, __ATOMIC_RELAXED);
	if ([result image])
		return result;
	NSData *jpeg = CFBridgingRelease(hakios_capture_jpeg());
	UIImage *image = jpeg.length ? [UIImage imageWithData:jpeg scale:screen.scale] : nil;
	if (!image)
		return result;
	if (!result)
		result = [NSClassFromString(@"_SSScreenCaptureResults") new];
	if ([result respondsToSelector:@selector(setImage:)]) {
		[result setImage:image];
		[result setFailureReasonIfImageIsNil:nil];
		log_capture(@"hakios screenshot: supplied the presented image to native ScreenshotServices");
	}
	return result;
}

static void install_native_capture(const struct mach_header *header, intptr_t slide)
{
	(void)header;
	(void)slide;
	size_t length;
	uintptr_t base = (uintptr_t)_dyld_get_shared_cache_range(&length);
	if (!base)
		return;
	if (!original_take_screenshot) {
		Method method = class_getInstanceMethod(NSClassFromString(@"SpringBoard"),
		    sel_registerName("_takeScreenshotWithOptionsCollection:presentationOptions:"));
		const uintptr_t offset = 0x1c589587cull - 0x180000000ull;
		if (method && length > offset && strcmp(method_getTypeEncoding(method), "v32@0:8@16@24") == 0 &&
		    (uintptr_t)method_getImplementation(method) == base + offset) {
			original_take_screenshot = (void *)method_getImplementation(method);
			method_setImplementation(method, (IMP)take_screenshot);
			log_capture(@"hakios screenshot: native button entry connected");
		}
	}
	if (!original_main_capture) {
		Method method = class_getInstanceMethod(NSClassFromString(@"_SBMainScreenScreenshotProvider"),
		    sel_registerName("captureScreenshot"));
		const uintptr_t offset = 0x1c5c9fca0ull - 0x180000000ull;
		if (method && length > offset && strcmp(method_getTypeEncoding(method), "@16@0:8") == 0 &&
		    (uintptr_t)method_getImplementation(method) == base + offset) {
			original_main_capture = (void *)method_getImplementation(method);
			method_setImplementation(method, (IMP)main_capture);
			log_capture(@"hakios screenshot: native main-screen provider installed");
		}
	}
	if (!original_capture_screen) {
		Method method = class_getInstanceMethod(NSClassFromString(@"SSSnapshotter"),
		    sel_registerName("_captureScreen:withScreenshotOptions:"));
		const uintptr_t offset = 0x1eecd7368ull - 0x180000000ull;
		if (method && length > offset && strcmp(method_getTypeEncoding(method), "@32@0:8@16@24") == 0 &&
		    (uintptr_t)method_getImplementation(method) == base + offset) {
			original_capture_screen = (void *)method_getImplementation(method);
			method_setImplementation(method, (IMP)capture_screen);
			log_capture(@"hakios screenshot: guarded 20H392 native snapshot provider installed");
		}
	}
}

static void dump_layer(CALayer *layer, unsigned depth)
{
	if (!layer || depth > 15)
		return;
	id content = layer.contents;
	log_capture([NSString stringWithFormat:@"hakios ui: %u %@ delegate=%@ name=%@ frame=%@ opacity=%.3f background=%@ contents=%@ filter=%@ filters=%@",
	    depth, NSStringFromClass(layer.class), NSStringFromClass([layer.delegate class]), layer.name, NSStringFromCGRect(layer.frame),
	    layer.opacity, layer.backgroundColor ? [UIColor colorWithCGColor:layer.backgroundColor] : nil,
	    content ? NSStringFromClass([content class]) : nil, layer.compositingFilter, layer.filters]);
	for (CALayer *child in layer.sublayers)
		dump_layer(child, depth + 1);
}

static void save_capture(void)
{
	NSData *jpeg = CFBridgingRelease(hakios_capture_jpeg());
	if (!jpeg.length) {
		log_capture(@"hakios photos: no presented frame");
		return;
	}
	PHPhotoLibrary *library = [PHPhotoLibrary sharedPhotoLibrary];
	__block NSString *identifier;
	[library performChanges:^{
		PHAssetCreationRequest *asset = [PHAssetCreationRequest creationRequestForAsset];
		PHAssetResourceCreationOptions *resource = [PHAssetResourceCreationOptions new];
		resource.originalFilename = @"HakiOS Screenshot.jpg";
		[asset addResourceWithType:PHAssetResourceTypePhoto data:jpeg options:resource];
		identifier = asset.placeholderForCreatedAsset.localIdentifier;
	} completionHandler:^(BOOL success, NSError *error) {
		if (!success || !identifier.length) {
			log_capture([NSString stringWithFormat:@"hakios photos: import failed (%@ %ld)",
			    error.domain, (long)error.code]);
			return;
		}
		PHAsset *asset = [PHAsset fetchAssetsWithLocalIdentifiers:@[identifier]
		    options:nil].firstObject;
		log_capture([NSString stringWithFormat:@"hakios photos: import committed, asset visible %d, %lux%lu",
		    asset != nil, (unsigned long)asset.pixelWidth, (unsigned long)asset.pixelHeight]);
	}];
}

static void present_capture(UIImage *image)
{
	id app = UIApplication.sharedApplication;
	Ivar field = class_getInstanceVariable([app class], "_screenCapturer");
	id capturer = field ? object_getIvar(app, field) : nil;
	Class request_class = NSClassFromString(@"SSUIShowScreenshotUIWithImageServiceRequest");
	if (!image || !request_class ||
	    ![capturer respondsToSelector:@selector(server:handleRequest:withCompletion:)]) {
		log_capture(@"hakios screenshot: native UI unavailable, keeping the PhotoKit capture");
		save_capture();
		return;
	}
	id request = [request_class new];
	[request setImage:image];
	[request setOptions:[NSClassFromString(@"SSUIServiceOptions") new]];
	[capturer server:nil handleRequest:request withCompletion:^{
		log_capture(@"hakios screenshot: native image request completed");
	}];
	log_capture(@"hakios screenshot: sent the presented image to the native screenshot UI");
}

__attribute__((constructor)) static void start_capture(void)
{
	int dump_token;
	notify_register_dispatch("com.hakios.ui-dump", &dump_token, dispatch_get_main_queue(), ^(int event) {
		(void)event;
		NSArray *windows = ((id (*)(id, SEL))objc_msgSend)(UIApplication.sharedApplication,
		    sel_registerName("windows"));
		for (UIWindow *window in windows) {
			log_capture([NSString stringWithFormat:@"hakios ui: window %@ level=%.1f hidden=%d",
			    NSStringFromClass(window.class), window.windowLevel, window.hidden]);
			if (!window.hidden)
				dump_layer(window.layer, 0);
		}
	});
	if (strcmp(getprogname(), "SpringBoard") != 0)
		return;
	_dyld_register_func_for_add_image(install_native_capture);
	int capture_token;
	notify_register_dispatch("com.hakios.capture-now", &capture_token, dispatch_get_main_queue(), ^(int event) {
		(void)event;
		SEL selector = sel_registerName("_takeScreenshotWithOptionsCollection:presentationOptions:");
		id app = UIApplication.sharedApplication;
		if (original_take_screenshot)
			take_screenshot(app, selector, nil, nil);
	});
	if (original_take_screenshot)
		return;
	__block unsigned previous;
	if (!capture_count(&previous))
		return;
	dispatch_queue_t queue = dispatch_queue_create("com.hakios.photos-capture", DISPATCH_QUEUE_SERIAL);
	int token;
	if (notify_register_dispatch("com.hakios.screen-capture", &token, queue, ^(int event) {
		(void)event;
		unsigned current;
		if (capture_count(&current) && current != previous) {
			previous = current;
			unsigned captured = __atomic_load_n(&native_captures, __ATOMIC_RELAXED);
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), queue, ^{
				if (__atomic_load_n(&native_captures, __ATOMIC_RELAXED) == captured) {
					dispatch_async(dispatch_get_main_queue(), ^{
						present_capture(presented_image());
					});
				}
			});
		}
	}) == NOTIFY_STATUS_OK) {
		log_capture(@"hakios photos: listening for the local screenshot gesture");
	}
}
