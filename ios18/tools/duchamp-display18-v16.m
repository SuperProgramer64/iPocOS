/* Layout for the centered camera on the POCO X6 Pro, on the 430pt canvas. */
#import <UIKit/UIKit.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <mach-o/dyld.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>

static const CGFloat canvas_width = 430.0;
static const CGFloat aperture_width = 80.0;
static const CGFloat aperture_height = 34.0;
static const CGFloat aperture_top = 1.5;
static const CGFloat status_bar_exclusion_width = 202.0;
static bool installed_shape, installed_size, installed_insets;

static void log_install(const char *method)
{
    char message[128];
    snprintf(message, sizeof(message), "DISPLAY18: installed %s", method);
    sysctlbyname("kern.hakios.say", NULL, NULL, message, strlen(message));
}

static Method method_with_signature(Class cls, SEL selector, const char *result,
                                    unsigned arguments)
{
    Method method = cls ? class_getInstanceMethod(cls, selector) : NULL;
    if (!method || method_getNumberOfArguments(method) != arguments)
        return NULL;
    char actual[192];
    method_getReturnType(method, actual, sizeof(actual));
    return strcmp(actual, result) == 0 ? method : NULL;
}

static void install_layout(const struct mach_header *header, intptr_t slide)
{
    (void)header;
    (void)slide;
    Class metrics = objc_getClass("SBUISystemApertureLayoutMetrics");
    SEL sizeSelector = sel_registerName("sensorRegionSize");
    if (!installed_size) {
        Method method = method_with_signature(metrics, sizeSelector, @encode(CGSize), 2);
        if (method) {
            IMP replacement = imp_implementationWithBlock(^CGSize(id receiver) {
                (void)receiver;
                return CGSizeMake(aperture_width, aperture_height);
            });
            installed_size = class_addMethod(metrics, sizeSelector, replacement,
                                             method_getTypeEncoding(method));
            if (!installed_size) {
                method_setImplementation(method, replacement);
                installed_size = true;
            }
            log_install("aperture size");
        }
    }
    SEL insetSelector = sel_registerName("minimumScreenEdgeInsets");
    if (!installed_insets) {
        Method method = method_with_signature(metrics, insetSelector,
                                               @encode(NSDirectionalEdgeInsets), 2);
        if (method) {
            IMP original = method_getImplementation(method);
            IMP replacement = imp_implementationWithBlock(^NSDirectionalEdgeInsets(id receiver) {
                NSDirectionalEdgeInsets insets = ((NSDirectionalEdgeInsets (*)(id, SEL))original)(
                    receiver, insetSelector);
                insets.top = aperture_top;
                return insets;
            });
            if (!class_addMethod(metrics, insetSelector, replacement, method_getTypeEncoding(method)))
                method_setImplementation(method, replacement);
            installed_insets = true;
            log_install("aperture top inset");
        }
    }
    Class shape = objc_getClass("UISDisplaySingleRectShape");
    Class meta = shape ? object_getClass(shape) : Nil;
    SEL shapeSelector = sel_registerName("sb_displayShapeForScreenType:");
    SEL initSelector = sel_registerName("initWithRect:");
    if (!installed_shape) {
        Method method = method_with_signature(meta, shapeSelector, "@", 3);
        Method initializer = method_with_signature(shape, initSelector, "@", 3);
        if (method && initializer) {
            char argument[128], rect_argument[128];
            method_getArgumentType(method, 2, argument, sizeof(argument));
            method_getArgumentType(initializer, 2, rect_argument, sizeof(rect_argument));
            if ((strcmp(argument, "q") != 0 && strcmp(argument, "Q") != 0)
                    || strcmp(rect_argument, @encode(CGRect)) != 0)
                return;
            IMP replacement = imp_implementationWithBlock(^id(id receiver, NSInteger screen_type) {
                (void)screen_type;
                CGRect rect = CGRectMake((canvas_width - status_bar_exclusion_width) / 2,
                    aperture_top, status_bar_exclusion_width, aperture_height);
                return ((id (*)(id, SEL, CGRect))objc_msgSend)([receiver alloc], initSelector, rect);
            });
            if (!class_addMethod(meta, shapeSelector, replacement, method_getTypeEncoding(method)))
                method_setImplementation(method, replacement);
            installed_shape = true;
            log_install("status bar exclusion area");
        }
    }
}

__attribute__((constructor)) static void init_display_layout(void)
{
    if (strcmp(getprogname(), "SpringBoard") != 0)
        return;
    char args[2048];
    size_t size = sizeof(args);
    if (sysctlbyname("kern.bootargs", args, &size, NULL, 0) != 0 ||
        !strstr(args, "fbwidth=1290 fbheight=2796 fbscale=3 "))
        return;
    _dyld_register_func_for_add_image(install_layout);
}
