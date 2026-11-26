/* SPDX-License-Identifier: MIT
 * Linux Panthor 1.0 requests over the HakiosCSF Darwin user client.
 * Each descriptor owns one connection. Unsupported fences/jobs return errors;
 * they are never declared completed locally. No fake Metal device is exposed.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/mman.h>
#include <IOKit/IOKitLib.h>
#include "xf86drm.h"
#define CLIENTS 64
#define MAPS 8192   /* the kernel allows a client 4096 buffers, each with temporary views besides; 1024 ran out in the widget gallery (trial 33) */
#define FLUSH_OFFSET (1ull<<56)
#define FLUSH_TYPE 0x40000000u
#define GPU_PAGE 16384ull
struct connection {int fd;io_connect_t port;unsigned references;};
static struct connection clients[CLIENTS];
struct mapping {void*address;uint64_t size;uint32_t type;io_connect_t port;};
static struct mapping mappings[MAPS];
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static struct connection *client(int fd){
 for(unsigned i=0;i<CLIENTS;i++)if(clients[i].port && clients[i].fd==fd)return &clients[i];
 return NULL;
}
static int error(kern_return_t r){
 switch(r){case 0:return 0;case kIOReturnBadArgument:return EINVAL;case kIOReturnNoMemory:return ENOMEM;
 case kIOReturnNotFound:return ENOENT;case kIOReturnTimeout:return ETIME;case kIOReturnBusy:return EBUSY;   /* ETIME: Linux's syncobj wait past its deadline, Mesa's VK_TIMEOUT (ETIMEDOUT lost the device, trial 43) */
 case kIOReturnVMError:return EFAULT;case kIOReturnUnsupported:return ENOTSUP;case kIOReturnNotReady:return EAGAIN;default:return EIO;}
}
/* IOKit can return the same native mapping for separate views of a buffer.
 * A host image copy must not revoke the allocator's long-lived CPU pointer. */
static kern_return_t unmap_cpu_view(struct mapping*m){
 for(unsigned i=0;i<MAPS;i++)if(&mappings[i]!=m && mappings[i].address==m->address &&
    mappings[i].port==m->port && mappings[i].type==m->type)return 0;
 return IOConnectUnmapMemory64(m->port,m->type,mach_task_self(),(uintptr_t)m->address);
}
int drmOpenWithType(const char*name,const char*busid,int type){
 (void)busid;
 if(!name || strcmp(name,"panthor") || type!=DRM_NODE_RENDER){errno=ENODEV;return -1;}
 io_service_t service=IOServiceGetMatchingService(0,IOServiceMatching("HakiosCSF"));
 if(!service){errno=ENODEV;return -1;}
 io_connect_t port=0;kern_return_t r=IOServiceOpen(service,mach_task_self(),0,&port);IOObjectRelease(service);
 if(r){errno=error(r);return -1;}
 int fd=open("/dev/null",O_RDWR|O_CLOEXEC);
 if(fd<0){IOServiceClose(port);return -1;}
 pthread_mutex_lock(&lock);
 for(unsigned i=0;i<CLIENTS;i++)if(!clients[i].port){clients[i]=(struct connection){fd,port,0};pthread_mutex_unlock(&lock);return fd;}
 pthread_mutex_unlock(&lock);close(fd);IOServiceClose(port);errno=EMFILE;return -1;
}
int drmClose(int fd){
 pthread_mutex_lock(&lock);struct connection*c=client(fd);
 if(!c){pthread_mutex_unlock(&lock);errno=EBADF;return -1;}
 if(c->references){pthread_mutex_unlock(&lock);errno=EBUSY;return -1;}
 for(unsigned i=0;i<MAPS;i++)if(mappings[i].address && mappings[i].port==c->port){
  unmap_cpu_view(&mappings[i]);memset(&mappings[i],0,sizeof(mappings[i]));
 }
 IOServiceClose(c->port);memset(c,0,sizeof(*c));pthread_mutex_unlock(&lock);return close(fd);
}
static int request(int fd,unsigned nr,void*data,size_t size){
 if(!data || !size || size>4096)return EINVAL;
 pthread_mutex_lock(&lock);struct connection*c=client(fd);
 if(!c){pthread_mutex_unlock(&lock);return EBADF;}
 c->references++;io_connect_t port=c->port;pthread_mutex_unlock(&lock);
 size_t returned=size;kern_return_t r=IOConnectCallStructMethod(port,nr,data,size,data,&returned);
 pthread_mutex_lock(&lock);c->references--;pthread_mutex_unlock(&lock);
 return r?error(r):returned==size?0:EIO;
}
int drmIoctl(int fd,unsigned long op,void*data){
 int e=request(fd,op&255,data,IOCPARM_LEN(op));if(e){errno=e;return -1;}return 0;
}
int drmCommandWriteRead(int fd,unsigned long nr,void*data,unsigned long size){return -request(fd,DRM_COMMAND_BASE+nr,data,size);}
int drmCommandWrite(int fd,unsigned long nr,const void*data,unsigned long size){return -request(fd,DRM_COMMAND_BASE+nr,(void*)data,size);}
drmVersionPtr drmGetVersion(int fd){
 pthread_mutex_lock(&lock);int valid=client(fd)!=NULL;pthread_mutex_unlock(&lock);
 if(!valid){errno=EBADF;return NULL;}
 drmVersionPtr v=calloc(1,sizeof(*v));if(!v)return NULL;
 v->version_major=1;v->name=strdup("panthor");v->date=strdup("");v->desc=strdup("Mali CSF on XNU");
 /* (trial 80) Panthor 1.1 where the kernel answers DRM_PANTHOR_DEV_QUERY_TIMESTAMP_INFO (asked for its size here): Mesa
  * then reads the GPU timestamp's frequency at device creation, which u_trace and timestamp queries need; a 1.1 device
  * whose kernel refused that query would not be made, so an older kernel keeps 1.0 */
 {struct {uint32_t type,size;uint64_t pointer;} q={2,0,0};
  if(request(fd,DRM_COMMAND_BASE+0x00,&q,sizeof q)==0 && q.size>=24)v->version_minor=1;}
 if(!v->name || !v->date || !v->desc){drmFreeVersion(v);errno=ENOMEM;return NULL;}
 v->name_len=strlen(v->name);v->desc_len=strlen(v->desc);return v;
}
void drmFreeVersion(drmVersionPtr v){if(v){free(v->name);free(v->date);free(v->desc);free(v);}}
/* What the kernel's dispatcher has: syncobjs, binary and timeline (hakios.panthor_sync.h). Nothing else is claimed. */
#define HP_CAP_SYNCOBJ 0x13
#define HP_CAP_SYNCOBJ_TIMELINE 0x14
int drmGetCap(int fd,uint64_t cap,uint64_t*value){
 pthread_mutex_lock(&lock);int valid=client(fd)!=NULL;pthread_mutex_unlock(&lock);
 if(!valid){errno=EBADF;return -1;}
 if(value && (cap==HP_CAP_SYNCOBJ || cap==HP_CAP_SYNCOBJ_TIMELINE)){*value=1;return 0;}
 errno=ENOTSUP;return -1;
}
void *hp_drm_mmap(int fd,uint64_t offset,uint64_t size,int prot){
 uint64_t type;
 /* IOKit maps writable pages read/write, including PanVK's write-only host image copies. */
 if(!size || (prot&~(PROT_READ|PROT_WRITE)) || !(prot&(PROT_READ|PROT_WRITE))){errno=EINVAL;return MAP_FAILED;}
 if(offset==FLUSH_OFFSET){if((prot&PROT_WRITE) || size>GPU_PAGE){errno=EACCES;return MAP_FAILED;}type=FLUSH_TYPE;}
 else {if(!offset || offset%GPU_PAGE || offset/GPU_PAGE>=FLUSH_TYPE){errno=EINVAL;return MAP_FAILED;}type=offset/GPU_PAGE;}
 pthread_mutex_lock(&lock);struct connection*c=client(fd);
 if(!c){pthread_mutex_unlock(&lock);errno=EBADF;return MAP_FAILED;}
 unsigned n;for(n=0;n<MAPS && mappings[n].address;n++){}
 if(n==MAPS){pthread_mutex_unlock(&lock);errno=ENOMEM;return MAP_FAILED;}
 mach_vm_address_t address=0;mach_vm_size_t length=0;
 kern_return_t r=IOConnectMapMemory64(c->port,(uint32_t)type,mach_task_self(),&address,&length,kIOMapAnywhere|((prot&PROT_WRITE)?0:kIOMapReadOnly));
 if(r || length<size){
  fprintf(stderr,"hp_drm_mmap: type %llu: IOKit %#x, asked %llu bytes, mapped %llu\n",(unsigned long long)type,r,(unsigned long long)size,(unsigned long long)length);
  if(!r){struct mapping failed={(void*)(uintptr_t)address,size,(uint32_t)type,c->port};unmap_cpu_view(&failed);}pthread_mutex_unlock(&lock);errno=r?error(r):EINVAL;return MAP_FAILED;}
 mappings[n]=(struct mapping){(void*)(uintptr_t)address,size,(uint32_t)type,c->port};pthread_mutex_unlock(&lock);return (void*)(uintptr_t)address;
}
int hp_drm_munmap(void*address,uint64_t size){
 pthread_mutex_lock(&lock);
 for(unsigned n=0;n<MAPS;n++)if(mappings[n].address==address && address && mappings[n].size==size){
  struct mapping*m=&mappings[n];kern_return_t r=unmap_cpu_view(m);
  if(!r)memset(m,0,sizeof(*m));pthread_mutex_unlock(&lock);if(r){errno=error(r);return -1;}return 0;
 }
 pthread_mutex_unlock(&lock);errno=EINVAL;return -1;
}
/* Pass the real DRM fence requests to the kernel. No local success shortcut. */
int drmSyncobjCreate(int fd,uint32_t flags,uint32_t*handle){struct drm_syncobj_create q={.flags=flags};int r=drmIoctl(fd,DRM_IOCTL_SYNCOBJ_CREATE,&q);if(!r)*handle=q.handle;return r;}
int drmSyncobjDestroy(int fd,uint32_t h){struct drm_syncobj_destroy q={.handle=h};return drmIoctl(fd,DRM_IOCTL_SYNCOBJ_DESTROY,&q);}
int drmSyncobjReset(int fd,const uint32_t*h,uint32_t n){struct drm_syncobj_array q={.handles=(uintptr_t)h,.count_handles=n};return drmIoctl(fd,DRM_IOCTL_SYNCOBJ_RESET,&q);}
int drmSyncobjSignal(int fd,const uint32_t*h,uint32_t n){struct drm_syncobj_array q={.handles=(uintptr_t)h,.count_handles=n};return drmIoctl(fd,DRM_IOCTL_SYNCOBJ_SIGNAL,&q);}
int drmSyncobjTimelineSignal(int fd,const uint32_t*h,uint64_t*p,uint32_t n){struct drm_syncobj_timeline_array q={.handles=(uintptr_t)h,.points=(uintptr_t)p,.count_handles=n};return drmIoctl(fd,DRM_IOCTL_SYNCOBJ_TIMELINE_SIGNAL,&q);}
int drmSyncobjWait(int fd,uint32_t*h,unsigned n,int64_t timeout,unsigned flags,uint32_t*first){struct drm_syncobj_wait q={.handles=(uintptr_t)h,.timeout_nsec=timeout,.count_handles=n,.flags=flags};int r=drmIoctl(fd,DRM_IOCTL_SYNCOBJ_WAIT,&q);if(!r && first)*first=q.first_signaled;return r;}
int drmSyncobjTimelineWait(int fd,uint32_t*h,uint64_t*p,unsigned n,int64_t timeout,unsigned flags,uint32_t*first){struct drm_syncobj_timeline_wait q={.handles=(uintptr_t)h,.points=(uintptr_t)p,.timeout_nsec=timeout,.count_handles=n,.flags=flags};int r=drmIoctl(fd,DRM_IOCTL_SYNCOBJ_TIMELINE_WAIT,&q);if(!r && first)*first=q.first_signaled;return r;}
int drmSyncobjQuery2(int fd,uint32_t*h,uint64_t*p,uint32_t n,uint32_t flags){struct drm_syncobj_timeline_array q={.handles=(uintptr_t)h,.points=(uintptr_t)p,.count_handles=n,.flags=flags};return drmIoctl(fd,DRM_IOCTL_SYNCOBJ_QUERY,&q);}
int drmSyncobjQuery(int fd,uint32_t*h,uint64_t*p,uint32_t n){return drmSyncobjQuery2(fd,h,p,n,0);}
int drmSyncobjTransfer(int fd,uint32_t dst,uint64_t dp,uint32_t src,uint64_t sp,uint32_t flags){struct drm_syncobj_transfer q={.src_handle=src,.dst_handle=dst,.src_point=sp,.dst_point=dp,.flags=flags};return drmIoctl(fd,DRM_IOCTL_SYNCOBJ_TRANSFER,&q);}
static int unsupported(void){errno=ENOTSUP;return -1;}
int drmPrimeHandleToFD(int fd,uint32_t h,uint32_t flags,int*out){(void)fd;(void)h;(void)flags;(void)out;return unsupported();}
int drmPrimeFDToHandle(int fd,int other,uint32_t*h){(void)fd;(void)other;(void)h;return unsupported();}
int drmSyncobjFDToHandle(int fd,int other,uint32_t*h){(void)fd;(void)other;(void)h;return unsupported();}
int drmSyncobjHandleToFD(int fd,uint32_t h,int*out){(void)fd;(void)h;(void)out;return unsupported();}
int drmSyncobjImportSyncFile(int fd,uint32_t h,int other){(void)fd;(void)h;(void)other;return unsupported();}
int drmSyncobjExportSyncFile(int fd,uint32_t h,int*out){(void)fd;(void)h;(void)out;return unsupported();}
/* The rest of libdrm that Mesa 26.3's PanVK and Vulkan runtime call. No /dev/dri on Darwin: no device is listed. */
int drmGetDevice2(int fd,uint32_t flags,drmDevicePtr*device){(void)fd;(void)flags;if(device)*device=NULL;return -ENOENT;}
int drmGetDevices2(uint32_t flags,drmDevicePtr devices[],int max){(void)flags;(void)devices;(void)max;return 0;}
int drmGetDeviceFromDevId(dev_t id,uint32_t flags,drmDevicePtr*device){(void)id;(void)flags;if(device)*device=NULL;return -ENOENT;}
void drmFreeDevice(drmDevicePtr*device){if(device)*device=NULL;}
void drmFreeDevices(drmDevicePtr devices[],int count){(void)devices;(void)count;}
char*drmGetDeviceNameFromFd2(int fd){(void)fd;return NULL;}
char*drmGetRenderDeviceNameFromFd(int fd){(void)fd;return NULL;}
int drmGetNodeTypeFromFd(int fd){pthread_mutex_lock(&lock);int valid=client(fd)!=NULL;pthread_mutex_unlock(&lock);if(!valid){errno=EBADF;return -1;}return DRM_NODE_RENDER;}
int drmGetMagic(int fd,drm_magic_t*magic){(void)fd;(void)magic;return unsupported();}
int drmCloseBufferHandle(int fd,uint32_t handle){struct drm_gem_close q={.handle=handle};return drmIoctl(fd,DRM_IOCTL_GEM_CLOSE,&q);}
/* HakiOS's request 0x60: a range of this process's pages (an IOSurface's, a no-copy buffer's) wired as a buffer */
struct hp_bo_host_request {uint64_t address,size;uint32_t handle,flags;};
int hp_drm_import_host(int fd,const void*address,uint64_t size,uint32_t*handle){
 struct hp_bo_host_request q={(uintptr_t)address,size,0,0};
 if(!address || !size || (((uintptr_t)address|size)&(GPU_PAGE-1))){errno=EINVAL;return -1;}
 int e=request(fd,0x60,&q,sizeof q);if(e){errno=e;return -1;}
 if(handle)*handle=q.handle;return 0;
}
