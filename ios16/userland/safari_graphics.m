/* On-demand Safari view/layer evidence. No polling and no rendering hooks. */
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#include <notify.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <sys/sysctl.h>
#include <syslog.h>
#include <unistd.h>

static unsigned lines;
static unsigned image_exports;
static BOOL export_images;
static void report(const char *format, ...);

static void export_image(CGImageRef image)
{
    size_t width = CGImageGetWidth(image), height = CGImageGetHeight(image);
    if (!export_images || width < 500 || height < 500 || image_exports >= 3)
        return;
    unsigned index = image_exports++;
    size_t small_width = 300, small_height = MIN((height * 300) / width, 1200);
    CGColorSpaceRef color = CGColorSpaceCreateDeviceRGB();
    if (!color || !small_height) {
        if (color) CGColorSpaceRelease(color);
        return;
    }
    CGContextRef context = CGBitmapContextCreate(NULL, small_width, small_height,
        8, small_width * 4, color, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(color);
    if (!context)
        return;
    CGContextDrawImage(context, CGRectMake(0, 0, small_width, small_height), image);
    CGImageRef small = CGBitmapContextCreateImage(context);
    CGContextRelease(context);
    if (!small)
        return;
    NSData *data = UIImageJPEGRepresentation([UIImage imageWithCGImage:small], 0.85);
    CGImageRelease(small);
    NSString *base64 = [data base64EncodedStringWithOptions:0];
    report("image-export %u source=%zux%zu bytes=%lu base64=%lu", index, width, height,
        (unsigned long)data.length, (unsigned long)base64.length);
    for (NSUInteger offset = 0; offset < base64.length; offset += 320) {
        NSString *chunk = [base64 substringWithRange:NSMakeRange(offset, MIN(320, base64.length - offset))];
        report("image-data %u %lu %s", index, (unsigned long)offset, chunk.UTF8String);
    }
    report("image-end %u", index);
}

static void report(const char *format, ...)
{
    char message[1024], line[1100];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    snprintf(line, sizeof(line), "hakios.safari[%d]: %s\n", getpid(), message);
    if (sysctlbyname("kern.hakios.say", NULL, NULL, line, strlen(line)) != 0)
        syslog(LOG_NOTICE, "%s", line);
}

static void image_info(CGImageRef image, unsigned depth)
{
    size_t width = CGImageGetWidth(image), height = CGImageGetHeight(image);
    report("%*simage %zux%zu bits=%zu/%zu row=%zu alpha=%u", depth * 2, "",
        width, height, CGImageGetBitsPerComponent(image), CGImageGetBitsPerPixel(image),
        CGImageGetBytesPerRow(image), (unsigned)CGImageGetAlphaInfo(image));
    export_image(image);
    if (!width || !height || width > 4096 || height > 8192)
        return;
    uint8_t pixels[8 * 8 * 4] = {0};
    CGColorSpaceRef color = CGColorSpaceCreateDeviceRGB();
    if (!color)
        return;
    CGContextRef context = CGBitmapContextCreate(pixels, 8, 8, 8, 32, color,
        kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(color);
    if (!context)
        return;
    CGContextSetInterpolationQuality(context, kCGInterpolationNone);
    CGContextDrawImage(context, CGRectMake(0, 0, 8, 8), image);
    unsigned different = 0;
    for (unsigned i = 1; i < 64; i++)
        if (memcmp(pixels, pixels + i * 4, 4) != 0)
            different++;
    report("%*spixels distinct_from_first=%u first=%u,%u,%u,%u center=%u,%u,%u,%u",
        depth * 2, "", different, pixels[0], pixels[1], pixels[2], pixels[3],
        pixels[144], pixels[145], pixels[146], pixels[147]);
    CGContextRelease(context);
}

static void layer_info(CALayer *layer, unsigned depth)
{
    if (!layer || depth > 18 || ++lines > 900)
        return;
    CGRect frame = layer.frame;
    id contents = layer.contents;
    report("%*slayer %s %p frame=%g,%g %gx%g hidden=%u alpha=%g contents=%s filters=%s composite=%s",
        depth * 2, "", object_getClassName(layer), layer, frame.origin.x, frame.origin.y,
        frame.size.width, frame.size.height, layer.hidden, layer.opacity,
        contents ? object_getClassName(contents) : "-",
        [[layer.filters description] UTF8String] ?: "-",
        [[layer.compositingFilter description] UTF8String] ?: "-");
    CGRect contentsRect = layer.contentsRect;
    report("%*scontentsRect=%g,%g %gx%g scale=%g gravity=%s", depth * 2, "",
        contentsRect.origin.x, contentsRect.origin.y, contentsRect.size.width,
        contentsRect.size.height, layer.contentsScale, layer.contentsGravity.UTF8String);
    if ([layer isKindOfClass:[CAGradientLayer class]]) {
        CAGradientLayer *gradient = (CAGradientLayer *)layer;
        report("%*sgradient colors=%s locations=%s start=%g,%g end=%g,%g", depth * 2, "",
            gradient.colors.description.UTF8String, gradient.locations.description.UTF8String,
            gradient.startPoint.x, gradient.startPoint.y, gradient.endPoint.x, gradient.endPoint.y);
    }
    if (layer.mask)
        report("%*smask=%s %p", depth * 2, "", object_getClassName(layer.mask), layer.mask);
    SEL backgroundFilters = sel_registerName("backgroundFilters");
    if ([layer respondsToSelector:backgroundFilters]) {
        id filters = ((id (*)(id, SEL))objc_msgSend)(layer, backgroundFilters);
        if (filters)
            report("%*sbackgroundFilters=%s", depth * 2, "", [[filters description] UTF8String]);
    }
    if (layer.backgroundColor) {
        size_t count = CGColorGetNumberOfComponents(layer.backgroundColor);
        const CGFloat *c = CGColorGetComponents(layer.backgroundColor);
        report("%*sbackground components=%zu %g %g %g %g", depth * 2, "", count,
            count > 0 ? c[0] : 0, count > 1 ? c[1] : 0,
            count > 2 ? c[2] : 0, count > 3 ? c[3] : 0);
    }
    if (contents && CFGetTypeID((__bridge CFTypeRef)contents) == CGImageGetTypeID())
        image_info((__bridge CGImageRef)contents, depth + 1);
    for (CALayer *child in layer.sublayers)
        layer_info(child, depth + 1);
}

static void view_info(UIView *view, unsigned depth)
{
    if (!view || depth > 18 || ++lines > 900)
        return;
    CGRect frame = view.frame;
    report("%*sview %s %p frame=%g,%g %gx%g hidden=%u alpha=%g layer=%p", depth * 2, "",
        object_getClassName(view), view, frame.origin.x, frame.origin.y,
        frame.size.width, frame.size.height, view.hidden, view.alpha, view.layer);
    if (strcmp(object_getClassName(view), "TabOverview") == 0) {
        unsigned count = 0;
        Ivar *ivars = class_copyIvarList(object_getClass(view), &count);
        for (unsigned i = 0; i < count; i++) {
            const char *type = ivar_getTypeEncoding(ivars[i]);
            if (type && type[0] == '@') {
                id value = object_getIvar(view, ivars[i]);
                report("%*sivar %s %s %p", depth * 2, "", ivar_getName(ivars[i]),
                    value ? object_getClassName(value) : "nil", value);
            }
        }
        free(ivars);
    }
    for (UIView *child in view.subviews)
        view_info(child, depth + 1);
}

static void dump(BOOL images)
{
    @autoreleasepool {
        export_images = images;
        image_exports = 0;
        report("begin images=%u", images);
        @try {
            for (UIWindow *window in UIApplication.sharedApplication.windows) {
                if (window.hidden)
                    continue;
                lines = 0;
                view_info(window, 0);
                lines = 0;
                layer_info(window.layer, 0);
            }
        } @catch (NSException *exception) {
            report("exception %s: %s", exception.name.UTF8String, exception.reason.UTF8String);
        }
        export_images = NO;
        report("end");
    }
}

__attribute__((constructor)) static void start(void)
{
    if (strcmp(getprogname(), "MobileSafari") != 0)
        return;
    int token;
    notify_register_dispatch("com.hakios.safari.inspect", &token, dispatch_get_main_queue(), ^(int event) {
        (void)event;
        dump(NO);
    });
    notify_register_dispatch("com.hakios.safari.images", &token, dispatch_get_main_queue(), ^(int event) {
        (void)event;
        dump(YES);
    });
}
