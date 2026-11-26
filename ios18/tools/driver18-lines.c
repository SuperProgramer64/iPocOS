#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int proc_kmsgbuf(void *, uint32_t);

int main(void)
{
    const uint32_t capacity = 256 * 1024;
    char *buffer = calloc(1, capacity + 1);
    if (!buffer)
        return 1;
    int length = proc_kmsgbuf(buffer, capacity);
    if (length <= 0 || (uint32_t)length > capacity) {
        perror("proc_kmsgbuf");
        free(buffer);
        return 1;
    }
    buffer[length] = '\0';
    char *state, *line = strtok_r(buffer, "\n", &state);
    while (line) {
        /* Apple80211's association trace contains lengths and errors only. */
        if ((strstr(line, "apple80211:") && strstr(line, "sets 20 (ASSOCIATE)")) ||
            strstr(line, "mtkbt: H4 transport opened") ||
            strstr(line, "mtkbt: native HCI command"))
            puts(line);
        line = strtok_r(NULL, "\n", &state);
    }
    free(buffer);
    return 0;
}
