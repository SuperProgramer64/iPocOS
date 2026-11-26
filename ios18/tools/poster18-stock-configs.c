#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void list_stock_files(const char *path, unsigned int depth)
{
    DIR *dir = opendir(path);
    if (!dir)
        return;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (entry->d_name[0] == '.')
            continue;
        char child[1024];
        int length = snprintf(child, sizeof(child), "%s/%s", path, entry->d_name);
        if (length < 0 || (size_t)length >= sizeof(child))
            continue;
        struct stat st;
        if (lstat(child, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode) && depth)
            list_stock_files(child, depth - 1);
        else if (S_ISREG(st.st_mode))
            printf("%lld %s\n", (long long)st.st_size, child);
    }
    closedir(dir);
}

static const char stock[] = "/private/var/mobile/Library/Application Support/PRBPosterExtensionDataStore"
    "/61/Extensions/com.apple.WallpaperKit.CollectionsPoster/configurations";

int main(int argc, char **argv)
{
    if (argc == 1) {
        list_stock_files(stock, 5);
        return 0;
    }
    if (argc != 2)
        return 2;
    const char *suffix = NULL;
    if (strcmp(argv[1], "config") == 0)
        suffix = "supplements/0/com.apple.posterkit.provider.supplementURL.homescreenConfiguration.plist";
    if (strcmp(argv[1], "home") == 0)
        suffix = "RuntimeSnapshot-home.atx";
    if (strcmp(argv[1], "lock") == 0)
        suffix = "RuntimeSnapshot-lock.atx";
    if (!suffix)
        return 2;

    DIR *dir = opendir(stock);
    if (!dir)
        return 1;
    struct dirent *entry;
    int fd = -1;
    while ((entry = readdir(dir))) {
        if (entry->d_name[0] == '.')
            continue;
        char path[1024];
        int length = snprintf(path, sizeof(path), "%s/%s/versions/0/%s",
            stock, entry->d_name, suffix);
        if (length >= 0 && (size_t)length < sizeof(path)) {
            fd = open(path, O_RDONLY | O_NOFOLLOW);
            if (fd >= 0)
                break;
        }
    }
    closedir(dir);
    if (fd < 0)
        return 1;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > (8 << 20)) {
        close(fd);
        return 1;
    }
    char buffer[65536];
    ssize_t received;
    while ((received = read(fd, buffer, sizeof(buffer))) > 0)
        if (fwrite(buffer, 1, (size_t)received, stdout) != (size_t)received) {
            close(fd);
            return 1;
        }
    close(fd);
    return received < 0;
}
