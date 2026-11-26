#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#include <stdint.h>
typedef struct { uint64_t hits, misses, stored, expired, errors, bypassed, evicted, invalidated; } HKPredictionCounters;
id hk_prediction_cached_query(IMP original, id store, SEL command, id query, NSError *__autoreleasing *error, uint64_t now_ns);
HKPredictionCounters hk_prediction_cache_counters(void);

void hk_prediction_cache_begin_batch(void);
void hk_prediction_cache_end_batch(void);
