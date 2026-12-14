/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CMF_SENINF_STREAM_H
#define CMF_SENINF_STREAM_H
#include <linux/ktime.h>
#define CMF_STREAM_FIRST_MS 5000
#define CMF_STREAM_GATE_MS 60000
#define CMF_STREAM_ACQUIRE_MS 250
#define CMF_STREAM_GATE_LIMIT_MS (CMF_STREAM_GATE_MS + CMF_STREAM_ACQUIRE_MS)
struct i2c_client;
int gc16b3c_trial_stream(struct i2c_client *client, unsigned int timeout_ms,
			ktime_t *started);
#endif
