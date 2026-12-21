// SPDX-License-Identifier: GPL-2.0-only
#include <linux/input.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <sys/ioctl.h>
int main(int argc, char **argv)
{
	char name[128] = {0};
	struct ff_effect fx = {.type=FF_RUMBLE, .id=-1, .replay.length=145,
		.u.rumble.strong_magnitude=0xe000};
	struct input_event ev = {.type=EV_FF, .value=1};
	int fd;
	if (argc != 2) return 2;
	fd = open(argv[1], O_RDWR|O_CLOEXEC);
	if (fd<0 || ioctl(fd, EVIOCGNAME(sizeof(name)), name)<0 ||
	    strcmp(name, "CMF RT6010 haptics")) return 3;
	if (ioctl(fd, EVIOCSFF, &fx)<0) { perror("upload"); return 4; }
	ev.code=fx.id;
	if (write(fd,&ev,sizeof(ev))!=sizeof(ev)) { perror("play"); return 5; }
	usleep(350000);
	return close(fd);
}
