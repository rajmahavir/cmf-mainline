// SPDX-License-Identifier: GPL-2.0
/*
 * gf-ctl: M2 bring-up tool for the CMF Phone 1 fingerprint board control.
 *
 * It only drives power, reset, SPI clock and the interrupt line through
 * /dev/goodix_fp and prints which netlink events arrive. It never talks to
 * the sensor over SPI and never sees fingerprint data.
 *
 *   gf-ctl on        power on, SPI clock on, one reset pulse (the stock idle state)
 *   gf-ctl off       SPI clock off, power off
 *   gf-ctl reset     like "on"
 *   gf-ctl listen    like "on", then arm the IRQ and print netlink events
 *                    until Ctrl-C
 *
 * Build on the phone:  cc -O2 -Wall -o gf-ctl gf-ctl.c
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <linux/netlink.h>

#include "cmf_goodix_fp.h"

static volatile sig_atomic_t stop;

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

static int do_ioctl(int fd, unsigned long req, void *arg, const char *name)
{
	if (ioctl(fd, req, arg) < 0) {
		fprintf(stderr, "%s: %s\n", name, strerror(errno));
		return -1;
	}
	printf("%s ok\n", name);
	return 0;
}

static const char *event_name(unsigned char cmd)
{
	switch (cmd) {
	case 0: return "test";
	case 1: return "irq";
	case 2: return "screen_off";
	case 3: return "screen_on";
	case 7: return "finger_down";
	case 8: return "finger_up";
	case 9: return "ui_ready";
	case 10: return "ui_disappear";
	default: return "other";
	}
}

static int listen_events(void)
{
	struct sockaddr_nl local = { .nl_family = AF_NETLINK, .nl_pid = getpid() };
	struct sockaddr_nl kernel = { .nl_family = AF_NETLINK };
	char buf[NLMSG_SPACE(64)];
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	int sk;

	sk = socket(AF_NETLINK, SOCK_RAW, CMF_GF_NETLINK_PROTO);
	if (sk < 0 || bind(sk, (struct sockaddr *)&local, sizeof(local)) < 0) {
		perror("netlink");
		return -1;
	}

	/* Any message registers this process as the event listener. */
	memset(buf, 0, sizeof(buf));
	nlh->nlmsg_len = NLMSG_SPACE(CMF_GF_NL_MSG_LEN);
	nlh->nlmsg_pid = getpid();
	if (sendto(sk, nlh, nlh->nlmsg_len, 0,
		   (struct sockaddr *)&kernel, sizeof(kernel)) < 0) {
		perror("netlink register");
		close(sk);
		return -1;
	}
	printf("listening, touch the sensor area (Ctrl-C to stop)\n");

	while (!stop) {
		ssize_t n = recv(sk, buf, sizeof(buf), 0);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			perror("recv");
			break;
		}
		if (n >= (ssize_t)NLMSG_HDRLEN + 1) {
			unsigned char cmd = *(unsigned char *)NLMSG_DATA(nlh);

			printf("event %u (%s)\n", cmd, event_name(cmd));
			fflush(stdout);
		}
	}
	close(sk);
	return 0;
}

int main(int argc, char **argv)
{
	const char *mode = argc > 1 ? argv[1] : "";
	__u32 spi_speed = 8000000;
	__u8 route = 0;
	int fd, ret = 0;

	if (strcmp(mode, "on") && strcmp(mode, "off") &&
	    strcmp(mode, "reset") && strcmp(mode, "listen")) {
		fprintf(stderr, "usage: %s on|off|reset|listen\n", argv[0]);
		return 2;
	}

	/* No SA_RESTART: glibc's signal() restarts recv(), so timeout(1) could
	 * never end "listen". */
	struct sigaction sa = { .sa_handler = on_signal };
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	fd = open("/dev/" CMF_GF_DEV_NAME, O_RDWR);
	if (fd < 0) {
		perror("/dev/" CMF_GF_DEV_NAME);
		return 1;
	}

	if (!strcmp(mode, "off")) {
		ret = do_ioctl(fd, GF_IOC_DISABLE_SPI_CLK, NULL, "spi_clk_off") ||
		      do_ioctl(fd, GF_IOC_DISABLE_POWER, NULL, "power_off");
		goto out;
	}

	if (do_ioctl(fd, GF_IOC_ENABLE_POWER, NULL, "power_on") ||
	    do_ioctl(fd, GF_IOC_ENABLE_SPI_CLK, &spi_speed, "spi_clk_on") ||
	    do_ioctl(fd, GF_IOC_RESET, NULL, "reset")) {
		ret = 1;
		goto out;
	}

	if (!strcmp(mode, "listen")) {
		if (do_ioctl(fd, GF_IOC_INIT, &route, "init") ||
		    do_ioctl(fd, GF_IOC_ENABLE_IRQ, NULL, "irq_on")) {
			ret = 1;
			goto out;
		}
		printf("netlink route %u\n", route);
		ret = listen_events() ? 1 : 0;
		ioctl(fd, GF_IOC_DISABLE_IRQ);
		ioctl(fd, GF_IOC_EXIT);
	}

out:
	/* The sensor stays as left; "gf-ctl off" switches it off. */
	close(fd);
	return ret ? 1 : 0;
}
