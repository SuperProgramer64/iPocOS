#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "mtkufs_core.h"

static int read_exact(const char *path, void *data, size_t size)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return 0;
    int ok = fread(data, 1, size, file) == size && fgetc(file) == EOF;
    fclose(file);
    return ok;
}

int main(int argc, char **argv)
{
    unsigned char gpt[4096 * 4], table[48], marker[4096];
    uint64_t android_first, android_last, ios_first, ios_last;
    if (argc != 5 || !read_exact(argv[1], gpt, 4096) ||
        !read_exact(argv[2], gpt + 4096, sizeof(gpt) - 4096) ||
        !read_exact(argv[3], table, sizeof(table)) || !read_exact(argv[4], marker, sizeof(marker)) ||
        mtkufs_gpt_find(gpt, sizeof(gpt), 4096, "userdata", &android_first, &android_last) ||
        mtkufs_gpt_find(gpt, sizeof(gpt), 4096, "hakios16", &ios_first, &ios_last) ||
        android_last + 1 != ios_first || android_last - android_first != ios_last - ios_first ||
        mtkufs_table_check(table, sizeof(table)) != 1 ||
        !mtkufs_var_marker_ok(marker, table, sizeof(table)))
        return 1;
    struct mtkufs_extent extent = mtkufs_table_row(table, 0);
    uint64_t capacity = (ios_last - ios_first + 1) * 4096;
    if (extent.physical >= capacity || extent.length > capacity - extent.physical)
        return 1;
    printf("Loader GPT parser and kernel data marker agree; each half is %" PRIu64 " bytes.\n", capacity);
}
