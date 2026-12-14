/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_GC16B3C_WARM_H
#define CMF_GC16B3C_WARM_H

#include <linux/ktime.h>

struct i2c_client;

#define GC16B3C_PREVIEW_WIDTH 2320U
#define GC16B3C_PREVIEW_HEIGHT 1744U

enum cmf_sensor_action {
	CMF_SENSOR_PREPARE,
	CMF_SENSOR_STREAM_ON,
	CMF_SENSOR_STANDBY,
	CMF_SENSOR_FINISH,
	CMF_SENSOR_KICK,
};

/* Caller holds the I2C client's device lock; owner identifies the stream. */
int gc16b3c_warm_capture(struct i2c_client *client, const void *owner,
			 enum cmf_sensor_action action, ktime_t *started);
/* Selects preview for this warm prepare only. Finish uses the common API. */
int gc16b3c_warm_prepare_preview(struct i2c_client *client, const void *owner);
#endif
