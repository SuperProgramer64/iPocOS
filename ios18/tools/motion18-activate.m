/* Native SCP-to-HID provider, with a separate finite CoreMotion self-test. */
#import <Foundation/Foundation.h>
#import <CoreMotion/CoreMotion.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "hakios.mtk_scp_abi.h"
#include "duchamp_motion_units.h"
#include "duchamp_orientation.h"

typedef struct __IOHIDEvent *HIDEvent;
typedef struct __IOHIDEventSystemClient *HIDClient;
typedef struct __IOHIDServiceClient *HIDService;
struct callbacks {
	uint64_t version;
	void (*notification)(void *,void *,HIDService,uint32_t,CFDictionaryRef);
	Boolean (*set_property)(void *,void *,HIDService,CFStringRef,CFTypeRef);
	CFTypeRef (*copy_property)(void *,void *,HIDService,CFStringRef);
	HIDEvent (*copy_event)(void *,void *,HIDService,uint32_t,HIDEvent,uint32_t);
	int (*output_event)(void *,void *,HIDService,HIDEvent);
	CFTypeRef (*copy_matching_event)(void *,void *,HIDService,CFDictionaryRef);
};
extern HIDClient IOHIDEventSystemClientCreateWithType(CFAllocatorRef,int,CFDictionaryRef);
extern void IOHIDEventSystemClientSetDispatchQueue(HIDClient,dispatch_queue_t);
extern void IOHIDEventSystemClientActivate(HIDClient);
extern void IOHIDEventSystemClientSetCancelHandler(HIDClient,dispatch_block_t);
extern void IOHIDEventSystemClientCancel(HIDClient);
extern HIDService IOHIDVirtualServiceClientCreateWithCallbacks(HIDClient,CFDictionaryRef,const struct callbacks *,void *,void *);
extern Boolean IOHIDVirtualServiceClientRemove(HIDService);
extern Boolean IOHIDVirtualServiceClientDispatchEvent(HIDService,HIDEvent);
extern HIDEvent IOHIDEventCreate(CFAllocatorRef,uint32_t,uint64_t,uint32_t);
extern HIDEvent IOHIDEventCreateDeviceOrientationEventWithUsage(CFAllocatorRef,uint64_t,uint32_t,uint32_t);
extern HIDEvent IOHIDEventCreateVendorDefinedEvent(CFAllocatorRef,uint64_t,uint32_t,uint32_t,uint32_t,const uint8_t *,CFIndex,uint32_t);
extern void IOHIDEventAppendEvent(HIDEvent,HIDEvent,uint32_t);
extern void IOHIDEventSetFloatValue(HIDEvent,uint32_t,double);

struct sensor {
	CFMutableDictionaryRef properties;
	CFMutableSetRef logged_properties;
	HIDService service;
	HIDEvent last;
	pthread_mutex_t lock;
	uint32_t type, event_type, gain;
	uint64_t samples, rejected;
	int64_t last_ns;
	atomic_bool opened;
	bool verbose;
};

static volatile sig_atomic_t stopping;
static void stop_requested(int signal_number) { (void)signal_number;stopping=1; }

static CFTypeRef copy_property(void *target,void *context,HIDService service,CFStringRef key)
{
	(void)target;(void)service;
	struct sensor *sensor=context;
	if(!key) return NULL;
	pthread_mutex_lock(&sensor->lock);
	CFTypeRef value=CFDictionaryGetValue(sensor->properties,key);
	if(value) CFRetain(value);
	pthread_mutex_unlock(&sensor->lock);
	return value;
}
static Boolean set_property(void *target,void *context,HIDService service,CFStringRef key,CFTypeRef value)
{
	(void)target;(void)service;
	struct sensor *sensor=context;
	if(!key || !value) return false;
	pthread_mutex_lock(&sensor->lock);
	CFDictionarySetValue(sensor->properties,key,value);
	if(sensor->verbose && CFSetGetCount(sensor->logged_properties)<24 && !CFSetContainsValue(sensor->logged_properties,key)) {
		char name[128]="?";
		CFStringGetCString(key,name,sizeof(name),kCFStringEncodingUTF8);
		CFSetAddValue(sensor->logged_properties,key);
		printf("motion_bridge: property type=%u key=%s\n",sensor->type,name);
	}
	pthread_mutex_unlock(&sensor->lock);
	if(key && value && CFEqual(key,CFSTR("DeviceOpenedByEventSystem")) && CFGetTypeID(value)==CFBooleanGetTypeID()) {
		atomic_store(&sensor->opened,CFBooleanGetValue(value));
	}
	return true;
}
static HIDEvent copy_event(void *target,void *context,HIDService service,uint32_t type,HIDEvent matching,uint32_t options)
{
	(void)target;(void)service;(void)matching;(void)options;
	struct sensor *sensor=context;
	pthread_mutex_lock(&sensor->lock);
	HIDEvent event=(!type || type==sensor->event_type) ? sensor->last : NULL;
	if(event) CFRetain(event);
	pthread_mutex_unlock(&sensor->lock);
	return event;
}
static CFTypeRef copy_matching_event(void *target,void *context,HIDService service,CFDictionaryRef matching)
{
	uint32_t type=0;
	CFTypeRef value=matching ? CFDictionaryGetValue(matching,CFSTR("EventType")) : NULL;
	if(value && CFGetTypeID(value)==CFNumberGetTypeID()) CFNumberGetValue(value,kCFNumberSInt32Type,&type);
	return copy_event(target,context,service,type,NULL,0);
}
static const struct callbacks service_callbacks={.version=2,.set_property=set_property,.copy_property=copy_property,.copy_event=copy_event,.copy_matching_event=copy_matching_event};

static void dispatch_event(struct sensor *sensor,HIDEvent event)
{
	if(!event || !sensor->service) return;
	pthread_mutex_lock(&sensor->lock);
	if(sensor->last) CFRelease(sensor->last);
	sensor->last=(HIDEvent)CFRetain(event);
	pthread_mutex_unlock(&sensor->lock);
	if(IOHIDVirtualServiceClientDispatchEvent(sensor->service,event)) sensor->samples++;
	else sensor->rejected++;
}

static void destroy_service(struct sensor *sensor)
{
	if(sensor->service) { IOHIDVirtualServiceClientRemove(sensor->service); CFRelease(sensor->service); }
	pthread_mutex_lock(&sensor->lock);
	if(sensor->last) CFRelease(sensor->last);
	sensor->last=NULL;
	pthread_mutex_unlock(&sensor->lock);
}

int main(int argc,char **argv)
{
	bool serve=argc==2 && !strcmp(argv[1],"--serve");
	unsigned seconds=argc>=2 && !serve ? (unsigned)atoi(argv[1]) : 15;
	bool standard=argc==3 && !strcmp(argv[2],"standard");
	if(argc>3 || (argc==3 && !standard && strcmp(argv[2],"native")) || seconds<2 || seconds>60) {
		fputs("usage: motion_bridge [2..60 seconds] [native|standard] | --serve\n",stderr);return 2;
	}
	setvbuf(stdout,NULL,_IONBF,0);
	if(!serve) alarm(seconds+25);
	signal(SIGTERM,stop_requested);signal(SIGINT,stop_requested);
	@autoreleasepool {
		int fd=open("/dev/hakios-scp-motion",O_RDONLY|O_NONBLOCK|O_CLOEXEC);
		if(fd<0) { perror("motion_bridge: sensorhub");return 1; }
		struct hakios_scp_info info={0};
		if(ioctl(fd,HAKIOS_SCP_GET_INFO,&info) || info.version!=1 || info.count>3) {
			perror("motion_bridge: sensor metadata");close(fd);return 1;
		}
		struct sensor sensors[3]={ {.type=1,.event_type=13,.lock=PTHREAD_MUTEX_INITIALIZER},
		    {.type=4,.event_type=20,.lock=PTHREAD_MUTEX_INITIALIZER},
		    {.type=0x8a,.event_type=10,.lock=PTHREAD_MUTEX_INITIALIZER} };
		for(unsigned j=0;j<3;j++) sensors[j].verbose=!serve;
		for(unsigned i=0;i<info.count;i++) for(unsigned j=0;j<2;j++) {
			if(info.sensors[i].type==sensors[j].type) sensors[j].gain=info.sensors[i].gain;
		}
		if(!sensors[0].gain || !sensors[1].gain) {
			printf("motion_bridge: missing actual gain, accel=%u gyro=%u\n",sensors[0].gain,sensors[1].gain);
			close(fd);return 1;
		}
		HIDClient client=IOHIDEventSystemClientCreateWithType(NULL,4,NULL);
		if(!client) { fputs("motion_bridge: HID client unavailable\n",stderr);close(fd);return 1; }
		dispatch_queue_t queue=dispatch_queue_create("duchamp.motion.probe",NULL);
		dispatch_semaphore_t cancelled=dispatch_semaphore_create(0);
		IOHIDEventSystemClientSetCancelHandler(client,^{dispatch_semaphore_signal(cancelled);});
		IOHIDEventSystemClientSetDispatchQueue(client,queue);
		IOHIDEventSystemClientActivate(client);
		usleep(200000);
		for(unsigned j=0;j<3;j++) {
			NSNumber *page=@(j==2 || standard?0x20:0xff00);
			NSNumber *usage=@(j==2?0x8a:(standard?(j==0?0x73:0x76):(j==0?3:9)));
			NSDictionary *properties=@{@"PrimaryUsagePage":page,@"PrimaryUsage":usage,
			    @"DeviceUsagePage":page,@"DeviceUsage":usage,
			    @"DeviceUsagePairs":@[@{@"DeviceUsagePage":page,@"DeviceUsage":usage}],
			    @"Built-In":@YES,@"Transport":@"SCP",@"Manufacturer":@"MediaTek",
			    @"Product":j==2?@"Duchamp device orientation":(j==0?@"Duchamp accelerometer":@"Duchamp gyroscope"),
			    @"VendorID":@0,@"ProductID":@(sensors[j].type),@"ReportInterval":@20000,
			    @"EventTypeMask":@(1u<<sensors[j].event_type)};
			sensors[j].properties=CFDictionaryCreateMutableCopy(NULL,0,(__bridge CFDictionaryRef)properties);
			sensors[j].logged_properties=CFSetCreateMutable(NULL,0,&kCFTypeSetCallBacks);
			sensors[j].service=IOHIDVirtualServiceClientCreateWithCallbacks(client,sensors[j].properties,&service_callbacks,NULL,&sensors[j]);
			printf("motion_bridge: service type=%u created=%d gain=%u usage=%u:%u\n",sensors[j].type,
			    sensors[j].service!=NULL,sensors[j].gain,page.unsignedIntValue,usage.unsignedIntValue);
			if(!sensors[j].service) {
				/* A cold-boot HID server may not accept virtual services yet. The
				 * launchd job retries with its throttle; process exit owns cleanup. */
				close(fd);_exit(3);
			}
		}
		CMMotionManager *manager=serve ? nil : [[CMMotionManager alloc] init];
		if(manager) {
			manager.gyroUpdateInterval=manager.accelerometerUpdateInterval=0.02;
			[manager startGyroUpdates];[manager startAccelerometerUpdates];
		}
		unsigned cm_gyro=0,cm_accel=0;double last_gyro=0,last_accel=0;
		mach_timebase_info_data_t timebase;mach_timebase_info(&timebase);
		int64_t anchor_ns=0;uint64_t anchor_ticks=0;
		struct duchamp_orientation orientation={0};
		NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:seconds];
		uint8_t record[36];size_t used=0;
		while(!stopping && (serve || [deadline timeIntervalSinceNow]>0)) {
			@autoreleasepool {
			ssize_t bytes=read(fd,record+used,sizeof(record)-used);
			if(bytes<0) { if(errno!=EAGAIN && errno!=EINTR) {perror("motion_bridge: read");break;} }
			else used+=(size_t)bytes;
			if(used==sizeof(record)) {
				used=0;
				if(record[1]==0 && (record[0]==1 || record[0]==4)) {
					struct sensor *sensor=&sensors[record[0]==1?0:1];
					int64_t ns;int32_t raw[3];double axes[3];
					memcpy(&ns,record+4,8);memcpy(raw,record+12,12);
					if(ns>sensor->last_ns && duchamp_motion_axes(sensor->type,raw,sensor->gain,axes)) {
						sensor->last_ns=ns;
						if(!anchor_ns) {anchor_ns=ns;anchor_ticks=mach_absolute_time();}
						uint64_t ticks;
						if(!duchamp_motion_ticks(ns,anchor_ns,anchor_ticks,timebase.numer,timebase.denom,&ticks)) continue;
						HIDEvent event=IOHIDEventCreate(NULL,sensor->event_type,ticks,0);
						if(event && sensor->service) {
							for(unsigned axis=0;axis<3;axis++) IOHIDEventSetFloatValue(event,(sensor->event_type<<16)+axis,axes[axis]);
							dispatch_event(sensor,event);
						}
						if(event) CFRelease(event);
						if(sensor->type==1) {
							unsigned changed=duchamp_orientation_update(&orientation,axes,ns);
							if(changed) {
								HIDEvent pose=IOHIDEventCreateDeviceOrientationEventWithUsage(NULL,ticks,100+orientation.current,0);
								/* CoreMotion's orientation decoder requires a separate
								 * sample timestamp child (page ff15, usage 2, 8 bytes).
								 * The event header alone becomes "orientation @ 0". */
								HIDEvent stamp=pose ? IOHIDEventCreateVendorDefinedEvent(NULL,ticks,0xff15,2,0,(const uint8_t *)&ns,sizeof(ns),0) : NULL;
								if(stamp) {
									IOHIDEventAppendEvent(pose,stamp,0);
									CFRelease(stamp);
									dispatch_event(&sensors[2],pose);
								}
								if(pose) CFRelease(pose);
								if(changed) printf("motion_bridge: derived orientation=%u\n",changed);
							}
						}
					}
				}
			}
			if(manager) {
				CMGyroData *gyro=manager.gyroData;CMAccelerometerData *accel=manager.accelerometerData;
				if(gyro.timestamp>last_gyro) {last_gyro=gyro.timestamp;cm_gyro++;}
				if(accel.timestamp>last_accel) {last_accel=accel.timestamp;cm_accel++;}
				[[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.002]];
			} else if(bytes<=0) {
				/* No diagnostic consumer or per-frame logging in the provider.
				 * Drain queued records first, then sleep between FIFO arrivals. */
				usleep(10000);
			}
			}
		}
		printf("motion_bridge: CoreMotion gyro=%u accelerometer=%u\n",cm_gyro,cm_accel);
		CMRotationRate rate=manager.gyroData.rotationRate;
		CMAcceleration gravity=manager.accelerometerData.acceleration;
		printf("motion_bridge: CoreMotion latest gyro=%.6f,%.6f,%.6f accel=%.6f,%.6f,%.6f\n",
		    rate.x,rate.y,rate.z,gravity.x,gravity.y,gravity.z);
		[manager stopGyroUpdates];[manager stopAccelerometerUpdates];
		for(unsigned j=0;j<3;j++) {
			printf("motion_bridge: type=%u gain=%u opened=%d dispatched=%llu rejected=%llu\n",sensors[j].type,sensors[j].gain,atomic_load(&sensors[j].opened),
			    (unsigned long long)sensors[j].samples,(unsigned long long)sensors[j].rejected);
			destroy_service(&sensors[j]);
		}
		/* Scheduled clients own asynchronous callbacks. Do not release their state
		 * while cancellation/removal still refers to the stack contexts. */
		IOHIDEventSystemClientCancel(client);
		if(dispatch_semaphore_wait(cancelled,dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_SEC))) {
			fputs("motion_bridge: HID cancellation timed out\n",stderr);
			_exit(2);
		}
		dispatch_sync(queue,^{});
		for(unsigned j=0;j<3;j++) {CFRelease(sensors[j].properties);CFRelease(sensors[j].logged_properties);}
		CFRelease(client);close(fd);
		return serve || (cm_gyro>=2 && cm_accel>=2) ? 0 : 1;
	}
}
