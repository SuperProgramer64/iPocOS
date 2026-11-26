/* Exercise only the radio's existing state and scan operations. */
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

struct apple80211_request {
    char interface[16];
    int32_t type;
    int32_t value;
    uint32_t length;
    void *data;
};
_Static_assert(sizeof(struct apple80211_request) == 40, "Apple80211 ioctl ABI");
#define WIFI_GET _IOWR('i', 201, struct apple80211_request)
#define WIFI_SET _IOW('i', 200, struct apple80211_request)

static int request(int socket_fd, unsigned long operation, int type,
    void *data, uint32_t length)
{
    struct apple80211_request req = {
        .interface = "en0", .type = type, .length = length, .data = data
    };
    int result = ioctl(socket_fd, operation, &req);
    int error = result < 0 ? errno : 0;
    printf("op=%#lx type=%d length=%" PRIu32 " errno=%d\n",
        operation, type, req.length, error);
    return error;
}

int main(int argc, char **argv)
{
    int socket_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (socket_fd < 0) {
        perror("Wi-Fi probe socket");
        return 1;
    }
    uint32_t power[6] = {0};
    uint32_t channels[1206] = {0};
    int error = request(socket_fd, WIFI_GET, 19, power, sizeof(power));
    printf("power: version=%" PRIu32 " radios=%" PRIu32 " first=%" PRIu32 "\n",
        power[0], power[1], power[2]);
    request(socket_fd, WIFI_GET, 27, channels, sizeof(channels));
    printf("channels: %" PRIu32 "\n", channels[1]);
    if (!error && power[2] && argc == 2 && strcmp(argv[1], "scan") == 0) {
        uint32_t scan[5456 / sizeof(uint32_t)] = {0};
        scan[0] = 1;
        scan[52 / sizeof(uint32_t)] = 2; /* passive, unfiltered scan */
        error = request(socket_fd, WIFI_SET, 10, scan, sizeof(scan));
    }
    close(socket_fd);
    return error ? 1 : 0;
}
