/* One-shot USB diagnostics. Read existing counters only when the Mac asks. */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <sys/mount.h>
#include <sys/proc_info.h>
#include <sys/sysctl.h>

int proc_listallpids(void *, int);
int proc_name(int, void *, uint32_t);
int proc_pidinfo(int, int, uint64_t, void *, int);

static uint64_t nanoseconds(uint64_t ticks)
{
	static mach_timebase_info_data_t timebase;
	if (!timebase.denom) mach_timebase_info(&timebase);
	return ticks / timebase.denom * timebase.numer +
	    ticks % timebase.denom * timebase.numer / timebase.denom;
}

static int value(const int *oid, unsigned count, const char *name)
{
	int query[CTL_MAXNAME + 2] = {0, 4};
	memcpy(query + 2, oid, count * sizeof(*oid));
	char format[256];
	size_t length = sizeof(format);
	if (sysctl(query, count + 2, format, &length, NULL, 0) || length < sizeof(unsigned))
		return 1;
	unsigned kind;
	memcpy(&kind, format, sizeof(kind));
	if (!(kind & CTLFLAG_RD) || (kind & CTLTYPE) == CTLTYPE_NODE)
		return 0;
	unsigned char data[65536];
	length = sizeof(data) - 1;
	if (sysctl((int *)oid, count, data, &length, NULL, 0)) {
		printf("%s error=%d (%s)\n", name, errno, strerror(errno));
		return 1;
	}
	printf("%s = ", name);
	if ((kind & CTLTYPE) == CTLTYPE_STRING) {
		data[length] = 0;
		printf("%s", (char *)data);
	} else if ((kind & CTLTYPE) == CTLTYPE_INT && length == sizeof(int)) {
		int number;
		memcpy(&number, data, sizeof(number));
		printf("%d", number);
	} else if ((kind & CTLTYPE) == CTLTYPE_QUAD && length == sizeof(int64_t)) {
		int64_t number;
		memcpy(&number, data, sizeof(number));
		printf("%" PRId64, number);
	} else {
		printf("%zu bytes hex=", length);
		for (size_t i = 0; i < length; i++)
			printf("%02x", data[i]);
	}
	putchar('\n');
	return 0;
}

static int named(const char *name)
{
	int oid[CTL_MAXNAME];
	size_t count = CTL_MAXNAME;
	if (sysctlnametomib(name, oid, &count)) {
		printf("%s error=%d\n", name, errno);
		return 1;
	}
	return value(oid, (unsigned)count, name);
}

static void driver_counters(void)
{
	int root[CTL_MAXNAME], current[CTL_MAXNAME], query[CTL_MAXNAME + 2] = {0, 2};
	size_t roots = CTL_MAXNAME;
	if (sysctlnametomib("kern.hakios", root, &roots))
		return;
	memcpy(current, root, roots * sizeof(*root));
	unsigned count = (unsigned)roots;
	for (;;) {
		memcpy(query + 2, current, count * sizeof(*current));
		size_t length = sizeof(current);
		if (sysctl(query, count + 2, current, &length, NULL, 0) ||
		    length < roots * sizeof(*root) || memcmp(current, root, roots * sizeof(*root)))
			break;
		count = (unsigned)(length / sizeof(*current));
		query[1] = 1;
		memcpy(query + 2, current, length);
		char name[512];
		length = sizeof(name) - 1;
		if (sysctl(query, count + 2, name, &length, NULL, 0) == 0) {
			name[length] = 0;
			(void)value(current, count, name);
		}
		query[1] = 2;
	}
}

static void vm_pressure(void)
{
	vm_statistics64_data_t stats = {0};
	mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
	mach_port_t host = mach_host_self();
	kern_return_t result = host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&stats, &count);
	mach_port_deallocate(mach_task_self(), host);
	if (result != KERN_SUCCESS || count < HOST_VM_INFO64_REV0_COUNT)
		return;
	printf("vm_pressure page_size=%lu free_pages=%u active_pages=%u inactive_pages=%u wired_pages=%u "
	    "compressor_pages=%u compressions=%llu decompressions=%llu pageouts=%llu\n",
	    (unsigned long)vm_page_size, stats.free_count, stats.active_count, stats.inactive_count,
	    stats.wire_count, stats.compressor_page_count, stats.compressions, stats.decompressions,
	    stats.pageouts);
}

int main(int argc, char **argv)
{
	printf("sample_uptime_ns=%llu\n", (unsigned long long)nanoseconds(mach_absolute_time()));
	if (argc > 1) {
		int failed = 0;
		for (int i = 1; i < argc; i++)
			failed |= named(argv[i]);
		return failed;
	}
	named("kern.bootargs");
	named("hw.memsize");
	named("hw.ncpu");
	vm_pressure();
	driver_counters();
	struct statfs fs;
	if (statfs("/private/var", &fs) == 0)
		printf("storage source=%s mounted=%s readonly=%d total=%llu available=%llu\n",
		    fs.f_mntfromname, fs.f_mntonname, !!(fs.f_flags & MNT_RDONLY),
		    (unsigned long long)fs.f_blocks * fs.f_bsize,
		    (unsigned long long)fs.f_bavail * fs.f_bsize);
	int pids[2048];
	int count = proc_listallpids(pids, sizeof(pids));
	for (int i = 0; i < count && i < (int)(sizeof(pids) / sizeof(*pids)); i++) {
		char name[64] = "?";
		struct proc_taskinfo info;
		proc_name(pids[i], name, sizeof(name));
		if (proc_pidinfo(pids[i], PROC_PIDTASKINFO, 0, &info, sizeof(info)) == sizeof(info))
			printf("process %d %s user_ns=%llu system_ns=%llu rss=%llu threads=%d\n",
			    pids[i], name, nanoseconds(info.pti_total_user), nanoseconds(info.pti_total_system),
			    info.pti_resident_size, info.pti_threadnum);
	}
	return 0;
}
