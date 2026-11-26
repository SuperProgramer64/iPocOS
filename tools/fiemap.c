/*
 * Where a file lies on its device: FS_IOC_FIEMAP, read only. Runs on the phone, from OrangeFox.
 * The UFS driver has no F2FS: it can only read a file by the blocks this prints.
 *
 *   fiemap FILE         the first 40 extents and the last
 *   fiemap -a FILE      all of them
 *   fiemap -p FILE      all of them, and pin the file first, so that F2FS's cleaner does not move it (changes no data)
 *
 * Built static, for OrangeFox has no filefrag: zig cc -target aarch64-linux-musl -static -Os
 */
#include <fcntl.h>
#include <linux/fiemap.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define BATCH 512

int main(int argc, char **argv)
{
	static char room[sizeof(struct fiemap) + BATCH * sizeof(struct fiemap_extent)];
	struct fiemap *map = (struct fiemap *)room;
	uint64_t start = 0, total = 0, count = 0, longest = 0;
	int fd, last = 0, all = 0;
	const char *path = argc > 1 ? argv[argc - 1] : "";

	if (argc == 3 && (strcmp(argv[1], "-a") == 0 || strcmp(argv[1], "-p") == 0)) {
		all = 1;
	} else if (argc != 2) {
		fprintf(stderr, "usage: fiemap [-a|-p] FILE\n");
		return 1;
	}
	fd = open(path, argc == 3 && argv[1][1] == 'p' ? O_RDWR : O_RDONLY);
	if (fd < 0) {
		perror("open");
		return 1;
	}
	if (argc == 3 && argv[1][1] == 'p') {
		uint32_t pin = 1;

		if (ioctl(fd, _IOW(0xf5, 13, uint32_t), &pin) < 0) {
			perror("pin");
		} else {
			fprintf(stderr, "pinned\n");
		}
	}
	while (!last) {
		map->fm_start = start;
		map->fm_length = ~0ULL;
		map->fm_flags = 0;
		map->fm_extent_count = BATCH;
		map->fm_mapped_extents = 0;
		if (ioctl(fd, FS_IOC_FIEMAP, map) < 0) {
			perror("FIEMAP");
			return 2;
		}
		if (map->fm_mapped_extents == 0) {
			break;
		}
		for (uint32_t i = 0; i < map->fm_mapped_extents; i++) {
			struct fiemap_extent *e = &map->fm_extents[i];

			if (all || count < 40 || (e->fe_flags & FIEMAP_EXTENT_LAST)) {
				printf("%llu logical %#llx physical %#llx length %#llx flags %#x\n", (unsigned long long)count,
				    (unsigned long long)e->fe_logical, (unsigned long long)e->fe_physical,
				    (unsigned long long)e->fe_length, e->fe_flags);
			}
			total += e->fe_length;
			if (e->fe_length > longest) {
				longest = e->fe_length;
			}
			count++;
			start = e->fe_logical + e->fe_length;
			if (e->fe_flags & FIEMAP_EXTENT_LAST) {
				last = 1;
			}
		}
	}
	printf("extents %llu mapped %#llx longest %#llx\n", (unsigned long long)count, (unsigned long long)total,
	    (unsigned long long)longest);
	return 0;
}
