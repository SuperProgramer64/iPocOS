/* Capture the presented BGRA IOSurface on a physical screenshot gesture. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurfaceRef.h>
#include <ImageIO/ImageIO.h>
#include <notify.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mount.h>
#include <sys/sysctl.h>
#include <unistd.h>

CFDataRef hakios_capture_jpeg(void)
{
	uint32_t sid = 0;
	size_t length = sizeof(sid);
	if (sysctlbyname("kern.hakios.fb_surface", &sid, &length, NULL, 0) || !sid)
		return NULL;
	IOSurfaceRef surface = IOSurfaceLookup(sid);
	if (!surface)
		return NULL;
	size_t w = IOSurfaceGetWidth(surface), h = IOSurfaceGetHeight(surface);
	size_t row = IOSurfaceGetBytesPerRow(surface);
	CFDataRef pixels = NULL;
	if (IOSurfaceGetPixelFormat(surface) == 0x42475241 && w && h && w <= 4096 &&
	    h <= 4096 && row >= w * 4 && row <= 32768 &&
	    IOSurfaceGetAllocSize(surface) >= row * h &&
	    IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == 0) {
		const void *base = IOSurfaceGetBaseAddress(surface);
		if (base)
			pixels = CFDataCreate(NULL, base, (CFIndex)(row * h));
		IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL);
	}
	CFRelease(surface);
	if (!pixels)
		return NULL;

	CGDataProviderRef provider = CGDataProviderCreateWithCFData(pixels);
	CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
	CGImageRef image = provider && space ? CGImageCreate(w, h, 8, 32, row, space,
	    kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst,
	    provider, NULL, false, kCGRenderingIntentDefault) : NULL;
	CFMutableDataRef jpeg = NULL;
	if (image) {
		jpeg = CFDataCreateMutable(NULL, 0);
		CGImageDestinationRef dst = jpeg ? CGImageDestinationCreateWithData(jpeg, CFSTR("public.jpeg"), 1, NULL) : NULL;
		bool encoded = false;
		if (dst) {
			double quality = 0.78;
			CFNumberRef q = CFNumberCreate(NULL, kCFNumberDoubleType, &quality);
			const void *key = kCGImageDestinationLossyCompressionQuality, *value = q;
			CFDictionaryRef opts = q ? CFDictionaryCreate(NULL, &key, &value, 1,
			    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks) : NULL;
			CGImageDestinationAddImage(dst, image, opts);
			encoded = CGImageDestinationFinalize(dst);
			if (opts) CFRelease(opts);
			if (q) CFRelease(q);
			CFRelease(dst);
		}
		if (!encoded && jpeg) {
			CFRelease(jpeg);
			jpeg = NULL;
		}
		CGImageRelease(image);
	}
	if (space) CGColorSpaceRelease(space);
	if (provider) CGDataProviderRelease(provider);
	CFRelease(pixels);
	return jpeg;
}

#ifndef HAKIOS_PHOTOS_CAPTURE
static void capture(void)
{
	CFDataRef jpeg = hakios_capture_jpeg();
	if (!jpeg)
		return;
	if (sysctlbyname("kern.hakios.usb_capture", NULL, NULL,
	    (void *)CFDataGetBytePtr(jpeg), (size_t)CFDataGetLength(jpeg)) == 0) {
		fprintf(stderr, "hakios capture: %ld JPEG bytes available over USB\n", CFDataGetLength(jpeg));
	}
	CFRelease(jpeg);
}

int main(void)
{
	struct statfs fs;
	if (statfs("/private/var/mobile", &fs) == 0)
		fprintf(stderr, "hakios storage: %s mounted at %s, capacity=%llu, available=%llu bytes\n",
		    fs.f_mntfromname, fs.f_mntonname, (unsigned long long)fs.f_blocks * fs.f_bsize,
		    (unsigned long long)fs.f_bavail * fs.f_bsize);
	unsigned previous = 0;
	for (;;) {
		unsigned requested;
		size_t length = sizeof(requested);
		if (sysctlbyname("kern.hakios.capture_requests", &requested, &length, NULL, 0) == 0 &&
		    requested != previous) {
			previous = requested;
			notify_post("com.hakios.screen-capture");
			capture();
		}
		usleep(100000);
	}
}
#endif
