/* SPDX-License-Identifier: MIT
 * A bench on the Mac for PanVK's start-up path: the real Darwin libdrm stand-in (panthor.drm.c) and the real kernel
 * request dispatcher (hakios.panthor_client.h) behind a stand-in for IOKit; the backend is a model that keeps memory in
 * the process and runs no GPU work (a submission "completes" without executing). Device values: our G615's identity
 * as measured on the POCO X6 Pro (vk_fill_test report). What it proves: the instance, device, VM, heap, group and submission requests that
 * PanVK makes are accepted, in the order and shapes it makes them. What it does not: anything a GPU does.
 */
#include <IOKit/IOKitLib.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "hakios.panthor_client.h"

static struct hp_client client;
static struct hp_device device = {
	.gpu = { .gpu_id = 0xb8a31030, .csf_id = 0x4100412, .l2_features = 0x7130306, .tiler_features = 0x809,
		 .mem_features = 0x301, .mmu_features = 0x2830, .thread_features = 0x4010000, .max_threads = 2048,
		 .thread_max_workgroup_size = 1024, .thread_max_barrier_size = 1024, .texture_features = { 0xc7fe001e }, .coherency_features = 1, .gpu_features = 0xf,
		 .as_present = 0xff, .selected_coherency = 31, .core_features = 4, .shader_present = 0x130013, .l2_present = 1, .tiler_present = 1 },
	.csif = { 8, 8, 96, 16, 4, 0 }   /* measured on the POCO X6 Pro, 2026-11-07 */,
};
static pthread_mutex_t kernel = PTHREAD_MUTEX_INITIALIZER;
static int requests[256], failures[256];

static void *allocbuf(void *c, uint64_t n) { void *p = NULL; return posix_memalign(&p, 16384, n) ? NULL : memset(p, 0, n); }
static void freebuf(void *c, void *p, uint64_t n) { free(p); }
static int putuser(void *c, uint64_t to, const void *p, uint32_t n) { memcpy((void *)(uintptr_t)to, p, n); return 0; }
static int getuser(void *c, void *out, uint64_t from, uint32_t n) { if (from < 4096) return -1; memcpy(out, (void *)(uintptr_t)from, n); return 0; }
static uint64_t now(void *c) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
static int vmcreate(void *c, uint64_t limit, uint64_t *out) { static uint64_t n = 0x1000; *out = n++; return 0; }
static int vmdestroy(void *c, uint64_t vm) { return 0; }
static int bind(void *c, uint64_t vm, uint64_t va, void *m, uint64_t off, uint64_t size, uint32_t flags) { return 0; }
static int unbind(void *c, uint64_t vm, uint64_t va, uint64_t size) { return 0; }
static int gcreate(void *c, uint64_t vm, const struct hp_group_create *a, const struct hp_queue_create *q, uint64_t *out)
{
	static uint64_t n = 0x2000;
	printf("bench: group with %u queue(s), rings", a->queues.count);
	for (unsigned i = 0; i < a->queues.count; i++) printf(" %u", q[i].ring_bytes);
	printf(", compute %#llx fragment %#llx tiler %#llx\n", (unsigned long long)a->compute_mask,
	       (unsigned long long)a->fragment_mask, (unsigned long long)a->tiler_mask);
	*out = n++;
	return 0;
}
static int gdestroy(void *c, uint64_t g) { return 0; }
static int gsubmit(void *c, uint64_t g, const struct hp_queue_submit *q, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++)
		printf("bench: submit queue %u, stream %#llx, %u bytes\n", q[i].queue_index, (unsigned long long)q[i].stream_addr, q[i].stream_size);
	return 0;   /* nothing runs: no GPU here */
}
static void syncmem(void *c, void *b, uint64_t o, uint64_t s) {}
static int writebuf(void *c, void *b, uint64_t o, const void *d, uint32_t n) { memcpy((char *)b + o, d, n); return 0; }

CFMutableDictionaryRef HPMatch(const char *n) { return (CFMutableDictionaryRef)1; }
io_service_t HPFind(mach_port_t p, CFDictionaryRef d) { return 1; }
kern_return_t HPOpen(io_service_t s, task_port_t t, uint32_t type, io_connect_t *c)
{
	*c = 42;
	client.ops = (struct hp_ops){ allocbuf, freebuf, putuser, NULL, getuser, now, vmcreate, vmdestroy, bind, unbind,
				      gcreate, gdestroy, gsubmit, syncmem, writebuf };
	return 0;
}
kern_return_t HPRelease(io_object_t o) { return 0; }
kern_return_t HPClose(io_connect_t c) { hp_cleanup(&client); return 0; }
kern_return_t HPCall(mach_port_t c, uint32_t n, const void *in, size_t len, void *out, size_t *outlen)
{
	int r;
	memcpy(out, in, len);
	do {
		pthread_mutex_lock(&kernel);
		r = hp_ioctl(&client, &device, n, out, len);
		pthread_mutex_unlock(&kernel);
		if (r == -7 && (n == 0xc3 || n == 0xca)) usleep(1000); else break;
	} while (1);
	if (n < 256) { if (!requests[n]++) printf("bench: first request %#x (%zu bytes): %d\n", n, len, r); if (r && r != -6 && failures[n]++ < 4) printf("bench: request %#x failed: %d\n", n, r); }
	if (n == 0x49 && r) {
		const struct hp_group_submit *g = out;
		printf("bench:   rejected submit: group %u, %u entries (stride %u)\n", g->handle, g->submits.count, g->submits.stride);
		for (unsigned i = 0; i < g->submits.count && i < 8; i++) {
			const struct hp_queue_submit *q = (const void *)(uintptr_t)(g->submits.array + i * g->submits.stride);
			printf("bench:     queue %u stream %#llx size %u flush %u pad %u syncs %u\n", q->queue_index, (unsigned long long)q->stream_addr,
			       q->stream_size, q->latest_flush, q->pad, q->syncs.count);
		}
		for (unsigned v = 0; v < HP_VMS; v++) for (unsigned m = 0; m < HP_MAPS; m++) if (client.vms[v].maps[m].size)
			printf("bench:     vm %u map %#llx +%#llx flags %#x\n", v + 1, (unsigned long long)client.vms[v].maps[m].va, (unsigned long long)client.vms[v].maps[m].size, client.vms[v].maps[m].flags);
	}
	*outlen = len;
	return !r ? 0 : r == -4 ? kIOReturnUnsupported : r == -2 ? kIOReturnNotFound : r == -3 ? kIOReturnNoMemory : r == -6 ? kIOReturnTimeout : kIOReturnBadArgument;
}
kern_return_t HPMap(io_connect_t c, uint32_t type, task_port_t t, mach_vm_address_t *addr, mach_vm_size_t *size, IOOptionBits o)
{
	static uint8_t flush_page[16384] __attribute__((aligned(16384)));
	if (type == HP_MEMORY_TYPE_FLUSH) { *addr = (uintptr_t)flush_page; *size = sizeof(flush_page); return 0; }
	struct hp_buffer *b = hp_buffer(&client, type);
	if (!b) return kIOReturnNotFound;
	*addr = (uintptr_t)b->memory;
	*size = b->size;
	return 0;
}
kern_return_t HPUnmap(io_connect_t c, uint32_t type, task_port_t t, mach_vm_address_t a) { return 0; }
