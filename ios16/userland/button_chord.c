/* Exercise the existing HID path with a bounded button chord over USB. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "hakios.input.h"

static int send_button(int fd, uint32_t type, uint32_t button)
{
	struct hakios_touch event = {.type = type, .finger = button};
	return write(fd, &event, sizeof(event)) == sizeof(event);
}

int main(int argc, char **argv)
{
	if (argc != 2 || (strcmp(argv[1], "screenshot") && strcmp(argv[1], "power-menu"))) {
		fprintf(stderr, "usage: button_chord screenshot|power-menu\n");
		return 2;
	}
	int fd = open(HAKIOS_TOUCH_DEVICE, O_WRONLY);
	if (fd < 0) {
		perror(HAKIOS_TOUCH_DEVICE);
		return 1;
	}
	int screenshot = strcmp(argv[1], "screenshot") == 0;
	uint32_t volume = screenshot ? HAKIOS_BUTTON_VOLUME_UP : HAKIOS_BUTTON_VOLUME_DOWN;
	int ok = send_button(fd, HAKIOS_BUTTON_DOWN, volume);
	ok &= send_button(fd, HAKIOS_BUTTON_DOWN, HAKIOS_BUTTON_LOCK);
	usleep(screenshot ? 150000 : 2500000);
	ok &= send_button(fd, HAKIOS_BUTTON_UP, HAKIOS_BUTTON_LOCK);
	ok &= send_button(fd, HAKIOS_BUTTON_UP, volume);
	close(fd);
	return ok ? 0 : 1;
}
