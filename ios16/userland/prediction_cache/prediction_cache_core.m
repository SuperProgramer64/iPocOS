/* Reuse successful native forecasts only within one widget-budget modulation batch.
 * No result is fabricated. Errors and nil always use the service; every batch starts with the native service.
 * Expiration is checked on access: no timer or background profiling worker.
 */
#import "prediction_cache_core.h"
#import <objc/message.h>
#include <dlfcn.h>

#define HK_FORECAST_TTL_NS 5000000000ULL
#define HK_FORECAST_ENTRIES 32
#define HK_FORECAST_KEY_BYTES 65536

@interface HKBatchForecast : NSObject
@property(strong) id owner;
@property(strong) id value;
@property uint64_t created;
@property uint64_t batch;
@end
@implementation HKBatchForecast
@end

static NSObject *guard;
static NSMutableDictionary<NSData *, HKBatchForecast *> *entries;
static NSMutableArray *observers;
static HKPredictionCounters counters;
static uint64_t generation, nextBatch;
static _Thread_local uint64_t currentBatch;
static _Thread_local unsigned batchDepth;

static void initializeCache(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        guard=[NSObject new];entries=[NSMutableDictionary new];observers=[NSMutableArray new];
        NSArray *notifications=@[@"_DKKnowledgeStorageDidInsertEventsNotification",
            @"_DKKnowledgeStorageDidDeleteEventsNotification", @"_DKKnowledgeStorageDidTombstoneEventsNotification",
            @"NSSystemClockDidChangeNotification", NSCalendarDayChangedNotification, NSSystemTimeZoneDidChangeNotification];
        for (NSString *fallback in notifications) {
            void *symbol=dlsym(RTLD_DEFAULT,[fallback UTF8String]);
            NSString *name=symbol ? *(__unsafe_unretained NSString **)symbol : fallback;
            if (![name isKindOfClass:NSString.class]) name=fallback;
            id token=[NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:nil usingBlock:^(__unused NSNotification *note){
                @synchronized(guard){ generation++;[entries removeAllObjects];counters.invalidated++; }
            }];
            [observers addObject:token];
        }
    });
}

static NSData *keyForQuery(id store,id query) {
    @try {
        Class prediction=NSClassFromString(@"_DKPredictionQuery");
        if (!prediction || ![query isKindOfClass:prediction]) return nil;
        id streams=[query valueForKey:@"eventStreams"];
        if (![streams isKindOfClass:NSArray.class] || [streams count]!=1) return nil;
        id stream=[streams objectAtIndex:0];
        if (![stream respondsToSelector:@selector(name)] || ![[stream valueForKey:@"name"] isEqual:@"/dasd/widgetView"]) return nil;
        NSError *error=nil;
        NSData *archive=[NSKeyedArchiver archivedDataWithRootObject:query requiringSecureCoding:YES error:&error];
        if (!archive || error || [archive length]>HK_FORECAST_KEY_BYTES) return nil;
        uintptr_t owner=(uintptr_t)(__bridge void *)store;
        NSMutableData *key=[NSMutableData dataWithBytes:&currentBatch length:sizeof(currentBatch)];
        [key appendBytes:&owner length:sizeof(owner)];
        [key appendData:archive];return key;
    } @catch (__unused NSException *exception) { return nil; }
}

static BOOL isPredictionTimeline(id value) {
    if (!value) return NO;
    Method method=class_getInstanceMethod(object_getClass(value),sel_registerName("isUnavailable"));
    if (!method || method_getNumberOfArguments(method)!=2) return NO;
    char type[16];method_getReturnType(method,type,sizeof(type));
    return type[0]=='B' || type[0]=='c';
}

id hk_prediction_cached_query(IMP original,id store,SEL command,id query,NSError *__autoreleasing *error,uint64_t now_ns) {
    initializeCache();
    // Without an empty error-out parameter there is no proof the result succeeded.
    NSData *key=currentBatch && error && !*error ? keyForQuery(store,query) : nil;
    if (!key) {
        @synchronized(guard){counters.bypassed++;}
        return ((id(*)(id,SEL,id,NSError *__autoreleasing *))original)(store,command,query,error);
    }
    uint64_t startedGeneration;
    @synchronized(guard) {
        HKBatchForecast *entry=entries[key];
        if (entry && entry.owner==store && entry.batch==currentBatch && now_ns>=entry.created && now_ns-entry.created<HK_FORECAST_TTL_NS) {
            counters.hits++;return entry.value;
        }
        if (entry){[entries removeObjectForKey:key];counters.expired++;}
        counters.misses++;startedGeneration=generation;
    }
    id value=((id(*)(id,SEL,id,NSError *__autoreleasing *))original)(store,command,query,error);
    if (*error) { @synchronized(guard){counters.errors++;} return value; }
    if (!isPredictionTimeline(value)) return value;
    @synchronized(guard) {
        // An event delivered during the original request invalidates its cache generation too.
        if (generation!=startedGeneration) return value;
        if ([entries count]>=HK_FORECAST_ENTRIES && !entries[key]) {
            NSData *oldest=nil;uint64_t first=UINT64_MAX;
            for (NSData *candidate in entries) {
                if (entries[candidate].created<first){first=entries[candidate].created;oldest=candidate;}
            }
            if(oldest){[entries removeObjectForKey:oldest];counters.evicted++;}
        }
        HKBatchForecast *entry=[HKBatchForecast new];entry.owner=store;entry.value=value;entry.created=now_ns;entry.batch=currentBatch;
        entries[key]=entry;counters.stored++;
    }
    return value;
}

HKPredictionCounters hk_prediction_cache_counters(void) {
    initializeCache();@synchronized(guard){return counters;}
}

void hk_prediction_cache_begin_batch(void) {
    initializeCache();
    if(batchDepth++ == 0) { @synchronized(guard){currentBatch=++nextBatch;} }
}
void hk_prediction_cache_end_batch(void) {
    if(!batchDepth || --batchDepth)return;
    @synchronized(guard) {
        for(NSData *key in [entries allKeys])
            if(entries[key].batch==currentBatch)[entries removeObjectForKey:key];
    }
    currentBatch=0;
}
