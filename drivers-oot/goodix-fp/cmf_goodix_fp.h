/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * Userspace interface of the CMF Phone 1 Goodix fingerprint board-control
 * driver.
 *
 * The sensor itself is driven by the Goodix trusted application inside the
 * Trustonic (Kinibi) TEE. Linux only switches its supply, reset line, SPI
 * clock and interrupt, and forwards interrupts and UI/touch events to the
 * vendor HAL over netlink. The ioctl numbers and netlink messages below are
 * the ones the stock HAL (libgf_hal.so) expects from /dev/goodix_fp.
 */
#ifndef _UAPI_CMF_GOODIX_FP_H
#define _UAPI_CMF_GOODIX_FP_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define CMF_GF_DEV_NAME		"goodix_fp"
#define CMF_GF_NETLINK_PROTO	29	/* returned by GF_IOC_INIT */
#define CMF_GF_NL_MSG_LEN	16	/* base payload size of every message */

/* netlink commands, first payload byte */
enum cmf_gf_netlink_cmd {
	GF_NETLINK_TEST		= 0,
	GF_NETLINK_IRQ		= 1,
	GF_NETLINK_SCREEN_OFF	= 2,
	GF_NETLINK_SCREEN_ON	= 3,
	GF_NETLINK_FINGER_DOWN	= 7,	/* + struct cmf_gf_coord */
	GF_NETLINK_FINGER_UP	= 8,	/* + struct cmf_gf_coord */
	GF_NETLINK_UI_READY	= 9,	/* + struct cmf_gf_ui */
	GF_NETLINK_UI_DISAPPEAR	= 10,	/* + struct cmf_gf_ui */
};

struct cmf_gf_coord {
	__s32 x;
	__s32 y;
};

struct cmf_gf_ui {
	__s32 hbm_status;
	__s32 ui_status;
};

/* GF_IOC_INPUT_KEY_EVENT */
enum cmf_gf_key {
	GF_KEY_NONE = 0,
	GF_KEY_HOME,
	GF_KEY_POWER,
	GF_KEY_MENU,
	GF_KEY_BACK,
	GF_KEY_CAMERA,
};

struct cmf_gf_key_event {
	__u32 key;	/* enum cmf_gf_key */
	__u32 value;	/* 1 = down, 0 = up */
};

struct cmf_gf_chip_info {
	__u8 vendor_id;
	__u8 mode;
	__u8 operation;
	__u8 reserved[5];
};

#define GF_IOC_MAGIC		'g'

#define GF_IOC_INIT		_IOR(GF_IOC_MAGIC, 0, __u8)
#define GF_IOC_EXIT		_IO(GF_IOC_MAGIC, 1)
#define GF_IOC_RESET		_IO(GF_IOC_MAGIC, 2)
#define GF_IOC_ENABLE_IRQ	_IO(GF_IOC_MAGIC, 3)
#define GF_IOC_DISABLE_IRQ	_IO(GF_IOC_MAGIC, 4)
#define GF_IOC_ENABLE_SPI_CLK	_IOW(GF_IOC_MAGIC, 5, __u32)
#define GF_IOC_DISABLE_SPI_CLK	_IO(GF_IOC_MAGIC, 6)
#define GF_IOC_ENABLE_POWER	_IO(GF_IOC_MAGIC, 7)
#define GF_IOC_DISABLE_POWER	_IO(GF_IOC_MAGIC, 8)
#define GF_IOC_INPUT_KEY_EVENT	_IOW(GF_IOC_MAGIC, 9, struct cmf_gf_key_event)
#define GF_IOC_ENTER_SLEEP_MODE	_IO(GF_IOC_MAGIC, 10)
#define GF_IOC_GET_FW_INFO	_IOR(GF_IOC_MAGIC, 11, __u8)
#define GF_IOC_REMOVE		_IO(GF_IOC_MAGIC, 12)
#define GF_IOC_CHIP_INFO	_IOW(GF_IOC_MAGIC, 13, struct cmf_gf_chip_info)
#define GF_IOC_NAV_EVENT	_IOW(GF_IOC_MAGIC, 14, __u32)
/* 15-17 are REE SPI transfers; the TEE build does not offer them. */
#define GF_IOC_TRANSFER_CMD_NR		15
#define GF_IOC_TRANSFER_RAW_CMD_NR	16
#define GF_IOC_SPI_INIT_CFG_CMD_NR	17

#endif /* _UAPI_CMF_GOODIX_FP_H */
