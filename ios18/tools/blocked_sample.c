/* SPDX-License-Identifier: MIT
 * prof_sample NAME SECONDS [INTERVAL_US]: a sampling profile of one process. Every INTERVAL_US (default 2000) each of its
 * threads that is running is suspended for the moment it takes to read its registers and walk its frame-pointer chain
 * (24 frames at most), then resumed. At the end, aggregated on the phone: samples per thread name; per address, the
 * samples it was the leaf of (self) and the samples it was anywhere in (inclusive, once per sample), the top of each;
 * and the load addresses of the images to symbolize with (HakiosMetal, the Vulkan driver) and the shared cache slide.
 * prof_sample -o FILE NAME SECONDS [INTERVAL_US]: the same, detached (the caller returns at once), into FILE;
 * prof_sample -r FILE: print FILE (once it says "end"). */
#include <fcntl.h>
#include <spawn.h>
#include <mach/mach.h>
#include <mach/arm/thread_status.h>
#include <mach-o/dyld_images.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
int proc_listallpids(void *, int);
int proc_name(int, void *, uint32_t);

#define FRAMES 24
#define NAMES 64
#define SLOTS (1u << 18)

static int read_task(task_t task, uint64_t address, void *out, size_t bytes)
{
	vm_size_t got = 0;
	return vm_read_overwrite(task, address, bytes, (vm_address_t)out, &got) == KERN_SUCCESS && got == bytes;
}

struct slot { uint64_t pc; uint32_t self, incl, name; };
static struct slot table[SLOTS];
static char names[NAMES][64];
static uint32_t name_samples[NAMES], name_count;

static uint32_t name_index(const char *name)
{
	for (uint32_t i = 0; i < name_count; i++) if (!strcmp(names[i], name)) return i;
	if (name_count == NAMES) return NAMES - 1;
	strlcpy(names[name_count], name, sizeof(names[0]));
	return name_count++;
}

static struct slot *slot_for(uint64_t pc, uint32_t name)
{
	uint64_t h = (pc * 0x9e3779b97f4a7c15ull ^ name) & (SLOTS - 1);
	for (uint32_t probe = 0; probe < SLOTS; probe++, h = (h + 1) & (SLOTS - 1)) {
		if (table[h].pc == pc && table[h].name == name) return &table[h];
		if (!table[h].pc) { table[h].pc = pc; table[h].name = name; return &table[h]; }
	}
	return NULL;
}

static int by_self(const void *a, const void *b) { return (int)((const struct slot *)b)->self - (int)((const struct slot *)a)->self; }
static int by_incl(const void *a, const void *b) { return (int)((const struct slot *)b)->incl - (int)((const struct slot *)a)->incl; }

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "-r")) {
		char buffer[65536];
		for (int tries = 0; tries < 300; tries++) {
			int fd = open(argv[2], O_RDONLY);
			ssize_t n = fd >= 0 ? read(fd, buffer, sizeof(buffer) - 1) : -1;
			if (fd >= 0) close(fd);
			if (n > 0) { buffer[n] = 0; if (strstr(buffer, "\nend\n")) break; }
			usleep(100000);
		}
		int fd = open(argv[2], O_RDONLY);
		if (fd < 0) { puts("prof_sample: no file"); return 1; }
		ssize_t n;
		while ((n = read(fd, buffer, sizeof(buffer))) > 0) fwrite(buffer, 1, (size_t)n, stdout);
		close(fd);
		return 0;
	}
	if (argc >= 5 && !strcmp(argv[1], "-o")) {
		/* a fresh process (posix_spawn, its own session), its output into FILE: a fork's child could not use the task port */
		posix_spawn_file_actions_t actions;
		posix_spawnattr_t attr;
		posix_spawn_file_actions_init(&actions);
		posix_spawn_file_actions_addopen(&actions, 1, argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
		posix_spawn_file_actions_addopen(&actions, 2, argv[2], O_WRONLY | O_APPEND, 0644);
		posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
		posix_spawnattr_init(&attr);
		posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID | POSIX_SPAWN_CLOEXEC_DEFAULT);   /* only 0, 1, 2: not the caller's connection */
		char *child_argv[8] = {argv[0], argv[3], argv[4], argc > 5 ? argv[5] : NULL, NULL};
		pid_t child = 0;
		int r = posix_spawn(&child, argv[0], &actions, &attr, child_argv, NULL);
		printf("prof_sample: %s %d into %s\n", r ? "spawn failed" : "started", r ? r : child, argv[2]);
		return r ? 1 : 0;
	}
	if (argc < 3) { puts("usage: prof_sample [-o FILE] NAME SECONDS [INTERVAL_US] | -r FILE"); return 2; }
	const double seconds = atof(argv[2]);
	const useconds_t interval = argc > 3 ? (useconds_t)atoi(argv[3]) : 2000;
	alarm((unsigned)seconds + 20);
	setvbuf(stdout, NULL, _IOFBF, 1 << 16);
	int pids[1024], count = proc_listallpids(pids, sizeof(pids)), pid = -1;
	for (int i = 0; i < count && i < 1024; i++) {
		char name[64] = {0};
		proc_name(pids[i], name, sizeof(name));
		if (!strcmp(name, argv[1])) { pid = pids[i]; break; }
	}
	if (pid < 0) { puts("prof_sample: process absent"); return 1; }
	task_t task = MACH_PORT_NULL;
	kern_return_t kr = task_for_pid(mach_task_self(), pid, &task);
	printf("prof_sample: %s pid=%d task=%d interval_us=%u\n", argv[1], pid, kr, interval);
	if (kr) return 1;
	task_dyld_info_data_t dyld = {0};
	mach_msg_type_number_t dn = TASK_DYLD_INFO_COUNT;
	if (task_info(task, TASK_DYLD_INFO, (task_info_t)&dyld, &dn) == KERN_SUCCESS) {
		struct dyld_all_image_infos info = {0};
		if (read_task(task, dyld.all_image_info_addr, &info, sizeof(info))) {
			printf("shared_cache_slide=%#llx\n", (unsigned long long)info.sharedCacheSlide);
			for (uint32_t k = 0; k < info.infoArrayCount && k < 1024; k++) {
				struct dyld_image_info loaded = {0};
				char path[1024] = {0};
				if (!read_task(task, (uint64_t)info.infoArray + k * sizeof(loaded), &loaded, sizeof(loaded))) break;
				if (!read_task(task, (uint64_t)loaded.imageFilePath, path, sizeof(path) - 1)) continue;
				if (strstr(path, "HakiosMetal") || strstr(path, "vulkan") || k == 0)
					printf("loaded_image=%#llx path=%s\n", (unsigned long long)loaded.imageLoadAddress, path);
			}
		}
	}
	struct timespec start, now;
	clock_gettime(CLOCK_MONOTONIC, &start);
	uint64_t rounds = 0, samples = 0, lost = 0;
	for (;;) {
		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec - start.tv_sec) + (now.tv_nsec - start.tv_nsec) / 1e9 >= seconds) break;
		thread_act_array_t threads = NULL;
		mach_msg_type_number_t n = 0;
		if (task_threads(task, &threads, &n) != KERN_SUCCESS) break;
		rounds++;
		for (unsigned j = 0; j < n; j++) {
			thread_extended_info_data_t ext = {0};
			mach_msg_type_number_t en = THREAD_EXTENDED_INFO_COUNT;
			if (thread_info(threads[j], THREAD_EXTENDED_INFO, (thread_info_t)&ext, &en) != KERN_SUCCESS) continue;
			/* Include blocked threads for the Settings freeze investigation. */
			if (thread_suspend(threads[j]) != KERN_SUCCESS) continue;
			arm_thread_state64_t state = {0};
			mach_msg_type_number_t sn = ARM_THREAD_STATE64_COUNT;
			uint64_t frames[FRAMES];
			unsigned depth = 0;
			if (thread_get_state(threads[j], ARM_THREAD_STATE64, (thread_state_t)&state, &sn) == KERN_SUCCESS) {
				frames[depth++] = arm_thread_state64_get_pc(state);
				uint64_t lr = arm_thread_state64_get_lr(state), fp = arm_thread_state64_get_fp(state);
				if (lr) frames[depth++] = lr;
				while (depth < FRAMES && fp && !(fp & 15)) {
					uint64_t pair[2];
					if (!read_task(task, fp, pair, sizeof(pair))) break;
					if (pair[1] && pair[1] != frames[depth - 1]) frames[depth++] = pair[1];
					if (pair[0] <= fp || pair[0] - fp > 1048576) break;
					fp = pair[0];
				}
			}
			thread_resume(threads[j]);
			if (!depth) continue;
			char name[64] = {0};
			strlcpy(name, ext.pth_name[0] ? ext.pth_name : "?", sizeof(name));
			uint32_t ni = name_index(name);
			name_samples[ni]++;
			samples++;
			for (unsigned f = 0; f < depth; f++) {
				uint64_t pc = frames[f] & 0x0000000fffffffffull;
				int seen = 0;
				for (unsigned g = 0; g < f; g++) if ((frames[g] & 0x0000000fffffffffull) == pc) seen = 1;
				struct slot *s = slot_for(pc, ni);
				if (!s) { lost++; continue; }
				if (f == 0) s->self++;
				if (!seen) s->incl++;
			}
		}
		for (unsigned j = 0; j < n; j++) mach_port_deallocate(mach_task_self(), threads[j]);
		vm_deallocate(mach_task_self(), (vm_address_t)threads, n * sizeof(thread_t));
		usleep(interval);
	}
	printf("rounds %llu samples %llu lost %llu\n", (unsigned long long)rounds, (unsigned long long)samples, (unsigned long long)lost);
	for (uint32_t i = 0; i < name_count; i++) printf("thread %u %s %u\n", i, names[i], name_samples[i]);
	static struct slot used[SLOTS];
	uint32_t m = 0;
	for (uint32_t i = 0; i < SLOTS; i++) if (table[i].pc) used[m++] = table[i];
	qsort(used, m, sizeof(used[0]), by_self);
	for (uint32_t i = 0; i < m && i < 150; i++) printf("self %u %u %#llx\n", used[i].self, used[i].name, (unsigned long long)used[i].pc);
	qsort(used, m, sizeof(used[0]), by_incl);
	for (uint32_t i = 0; i < m && i < 300; i++) printf("incl %u %u %#llx\n", used[i].incl, used[i].name, (unsigned long long)used[i].pc);
	mach_port_deallocate(mach_task_self(), task);
	puts("end");
	fflush(stdout);
	return 0;
}
