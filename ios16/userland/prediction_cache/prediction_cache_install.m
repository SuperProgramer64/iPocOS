/* Native dasd adapter. Counter reporting uses the existing finite USB diagnostics lease. */
#import "prediction_cache_core.h"
#import <objc/message.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>
static _Atomic(uint64_t) lastCheck;
static void say(const char *format,...) {
 char line[384];va_list ap;va_start(ap,format);int n=vsnprintf(line,sizeof(line),format,ap);va_end(ap);
 if(n>0)sysctlbyname("kern.hakios.say",NULL,NULL,line,(size_t)n<sizeof(line)?(size_t)n:sizeof(line)-1);
}
static void reportWhenRequested(uint64_t now,id query,id value) {
 uint64_t previous=atomic_load_explicit(&lastCheck,memory_order_relaxed);
 if(now<previous || now-previous<5000000000ULL || !atomic_compare_exchange_strong(&lastCheck,&previous,now))return;
 int seconds=0;size_t length=sizeof(seconds);
 if(sysctlbyname("kern.hakios.diagnostic_seconds",&seconds,&length,NULL,0) || seconds<=0)return;
 @try {
  id streams=[query respondsToSelector:sel_registerName("eventStreams")] ? [query valueForKey:@"eventStreams"] : nil;
  NSString *stream=[streams count]==1 ? [[streams objectAtIndex:0] valueForKey:@"name"] : @"other";
  Method method=class_getInstanceMethod(object_getClass(value),sel_registerName("isUnavailable"));
  char type[16]={0};if(method)method_getReturnType(method,type,sizeof(type));
  int unavailable=-1;
  if(method && (type[0]=='B' || type[0]=='c'))unavailable=((BOOL(*)(id,SEL))objc_msgSend)(value,sel_registerName("isUnavailable"));
  say("prediction_cache_result: stream=%s class=%s nil=%d unavailable=%d encoding=%s\n",
      [stream UTF8String],value?object_getClassName(value):"nil",value==nil,unavailable,type);
 } @catch(__unused NSException *e) {}
 HKPredictionCounters c=hk_prediction_cache_counters();
 say("prediction_cache: hits=%llu misses=%llu stored=%llu expired=%llu errors=%llu bypassed=%llu evicted=%llu invalidated=%llu\n",
  (unsigned long long)c.hits,(unsigned long long)c.misses,(unsigned long long)c.stored,(unsigned long long)c.expired,
  (unsigned long long)c.errors,(unsigned long long)c.bypassed,(unsigned long long)c.evicted,(unsigned long long)c.invalidated);
}
__attribute__((constructor)) static void install(void) {
 @autoreleasepool {
  if(strcmp(getprogname(),"dasd"))return;
  Class store=NSClassFromString(@"_DKKnowledgeStore");SEL selector=sel_registerName("executeQuery:error:");
  Method method=class_getInstanceMethod(store,selector);char result[16]={0};
  if(method)method_getReturnType(method,result,sizeof(result));
  if(!method || method_getNumberOfArguments(method)!=4 || result[0]!='@') {
   say("prediction_cache: native interface mismatch; no hook installed\n");return;
  }
  Class modulator=NSClassFromString(@"_DASBudgetModulator");
  SEL batchSelector=sel_registerName("modulateBudgets:lastModulatedAt:forNumberOfModulationSlots:atDate:");
  Method batchMethod=class_getInstanceMethod(modulator,batchSelector);char batchType[16]={0};
  if(batchMethod)method_getReturnType(batchMethod,batchType,sizeof(batchType));
  if(!batchMethod || method_getNumberOfArguments(batchMethod)!=6 || batchType[0]!='v') {
   say("prediction_cache: budget batch interface mismatch; no hook installed\n");return;
  }
  IMP batchOriginal=method_getImplementation(batchMethod);
  IMP batchReplacement=imp_implementationWithBlock(^(id receiver,id budgets,id last,int slots,id date){
   uint64_t began=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
   HKPredictionCounters before=hk_prediction_cache_counters();
   hk_prediction_cache_begin_batch();
   @try { ((void(*)(id,SEL,id,id,int,id))batchOriginal)(receiver,batchSelector,budgets,last,slots,date); }
   @finally { hk_prediction_cache_end_batch(); }
   static _Atomic(unsigned) reported;
   if(atomic_fetch_add(&reported,1)<3) {
    HKPredictionCounters after=hk_prediction_cache_counters();
    say("prediction_cache_batch: slots=%d budgets=%lu elapsed_ms=%llu hits=%llu misses=%llu\n",slots,
     (unsigned long)[budgets count],(unsigned long long)((clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-began)/1000000),
     (unsigned long long)(after.hits-before.hits),(unsigned long long)(after.misses-before.misses));
   }
  });
  if(!batchReplacement)return;
  IMP original=method_getImplementation(method);
  IMP replacement=imp_implementationWithBlock(^id(id receiver,id query,NSError *__autoreleasing *error){
   uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
   id value=hk_prediction_cached_query(original,receiver,selector,query,error,now);
   reportWhenRequested(now,query,value);return value;
  });
  if(!replacement)return;
  method_setImplementation(method,replacement);
  method_setImplementation(batchMethod,batchReplacement);
  say("prediction_cache: installed in dasd; batch-scoped native widget forecasts; TTL=5000ms entries=32\n");
 }
}
