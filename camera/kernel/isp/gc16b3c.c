// SPDX-License-Identifier: GPL-2.0-only
/*
 * GalaxyCore GC16B3C sensor support for the CMF Phone 1.
 * Power sequence and mode metadata follow Nothing's GPL imgsensor driver,
 * android_kernel_modules_nothing_mt6878 commit 5f75a3b13e81.
 */
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pinctrl/consumer.h>
#include <linux/property.h>
#include <linux/regulator/consumer.h>

#include <media/mipi-csi2.h>
#include <media/v4l2-async.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-subdev.h>

#include <linux/workqueue.h>

#include "gc16b3c-preview.h"
#include "cmf-seninf-stream.h"
#include "cmf-gc16b3c-warm.h"

#define GC16B3C_CHIP_ID		0x16b3
#define GC16B3C_XCLK		24000000
#define GC16B3C_WIDTH		2304
#define GC16B3C_HEIGHT		1296
#define GC16B3C_FPS		30
#define GC16B3C_CODE		MEDIA_BUS_FMT_SRGGB10_1X10
#define GC16B3C_MODE_SELECT	0x0100
#define GC16B3C_STREAMING	0x01
#define GC16B3C_STANDBY		0x80
#define GC16B3C_MODE_TIMEOUT_MS	500

/* Nothing normal-video timing and register units. */
#define GC16B3C_PIXEL_RATE	612000000
#define GC16B3C_LINK_FREQ	350400000
#define GC16B3C_LINE_LENGTH	5508
#define GC16B3C_FRAME_LENGTH	3664
#define GC16B3C_EXPOSURE_REG	0x0202
#define GC16B3C_EXPOSURE_MIN	4
#define GC16B3C_EXPOSURE_MARGIN	16
#define GC16B3C_EXPOSURE_STEP	2
#define GC16B3C_EXPOSURE_DEF	0x0648
#define GC16B3C_GAIN_REG		0x0204
#define GC16B3C_GAIN_UNIT	0x0400
#define GC16B3C_GAIN_MAX		(16 * GC16B3C_GAIN_UNIT)

static bool skip_init_once;
module_param(skip_init_once, bool, 0400);
MODULE_PARM_DESC(skip_init_once, "Skip vendor initialization for one M3 cold-start trial");

enum gc16b3c_supply { GC16B3C_DOVDD, GC16B3C_DVDD, GC16B3C_AVDD };

static const char * const gc16b3c_supply_names[] = {
	[GC16B3C_DOVDD] = "dovdd",
	[GC16B3C_DVDD] = "dvdd",
	[GC16B3C_AVDD] = "avdd",
};

struct gc16b3c {
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct v4l2_ctrl_handler ctrls;
	struct v4l2_ctrl *exposure;
	struct v4l2_ctrl *gain;
	struct clk *xclk;
	struct gpio_desc *reset;
	struct pinctrl *pins;
	struct pinctrl_state *clock_off;
	struct pinctrl_state *clock_on;
	struct regulator_bulk_data supplies[ARRAY_SIZE(gc16b3c_supply_names)];
	struct mutex stream_lock;
	u16 applied_exposure, applied_gain;
	unsigned int control_failures;
	struct delayed_work trial_timeout;
	struct delayed_work warm_watchdog;
	const void *warm_owner;
	int warm_error;
	bool warm_powered;
	int trial_stop_error;
	bool streaming;
};

static void gc16b3c_format(struct v4l2_mbus_framefmt *fmt)
{
	*fmt = (struct v4l2_mbus_framefmt) {
		.width = GC16B3C_WIDTH,
		.height = GC16B3C_HEIGHT,
		.code = GC16B3C_CODE,
		.field = V4L2_FIELD_NONE,
		.colorspace = V4L2_COLORSPACE_RAW,
	};
}

static int gc16b3c_init_state(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *state)
{
	gc16b3c_format(v4l2_subdev_state_get_format(state, 0));
	return 0;
}

static int gc16b3c_enum_code(struct v4l2_subdev *sd,
			     struct v4l2_subdev_state *state,
			     struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->pad || code->index)
		return -EINVAL;
	code->code = GC16B3C_CODE;
	return 0;
}

static int gc16b3c_enum_size(struct v4l2_subdev *sd,
			     struct v4l2_subdev_state *state,
			     struct v4l2_subdev_frame_size_enum *size)
{
	if (size->pad || size->index || size->code != GC16B3C_CODE)
		return -EINVAL;
	size->min_width = size->max_width = GC16B3C_WIDTH;
	size->min_height = size->max_height = GC16B3C_HEIGHT;
	return 0;
}

static int gc16b3c_enum_interval(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state,
				 struct v4l2_subdev_frame_interval_enum *interval)
{
	if (interval->pad || interval->index || interval->code != GC16B3C_CODE ||
	    interval->width != GC16B3C_WIDTH || interval->height != GC16B3C_HEIGHT)
		return -EINVAL;
	interval->interval.numerator = 1;
	interval->interval.denominator = GC16B3C_FPS;
	return 0;
}

static int gc16b3c_set_format(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *state,
			      struct v4l2_subdev_format *format)
{
	if (format->pad || format->stream)
		return -EINVAL;
	gc16b3c_format(&format->format);
	*v4l2_subdev_state_get_format(state, 0) = format->format;
	return 0;
}

static int gc16b3c_get_frame_desc(struct v4l2_subdev *sd, unsigned int pad,
				  struct v4l2_mbus_frame_desc *desc)
{
	if (pad)
		return -EINVAL;

	/* The vendor normal-video mode sends only image data on VC0. */
	*desc = (struct v4l2_mbus_frame_desc) {
		.type = V4L2_MBUS_FRAME_DESC_TYPE_CSI2,
		.num_entries = 1,
		.entry[0] = {
			.pixelcode = GC16B3C_CODE,
			.bus.csi2 = { .vc = 0, .dt = MIPI_CSI2_DT_RAW10 },
		},
	};
	return 0;
}

static const struct v4l2_subdev_pad_ops gc16b3c_pad_ops = {
	.enum_mbus_code = gc16b3c_enum_code,
	.enum_frame_size = gc16b3c_enum_size,
	.enum_frame_interval = gc16b3c_enum_interval,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = gc16b3c_set_format,
	.get_frame_desc = gc16b3c_get_frame_desc,
};

static const struct v4l2_subdev_internal_ops gc16b3c_internal_ops = {
	.init_state = gc16b3c_init_state,
};

static int gc16b3c_read_byte(struct i2c_client *client, u16 reg, u8 *value)
{
	u8 address[] = { reg >> 8, reg };
	struct i2c_msg messages[] = {
		{ .addr = client->addr, .len = sizeof(address), .buf = address },
		{ .addr = client->addr, .flags = I2C_M_RD, .len = 1, .buf = value },
	};
	int ret;

	ret = __i2c_transfer(client->adapter, messages, ARRAY_SIZE(messages));
	if (ret == ARRAY_SIZE(messages))
		return 0;
	return ret < 0 ? ret : -EIO;
}

static int gc16b3c_write_byte(struct i2c_client *client, u16 reg, u8 value)
{
	u8 data[] = { reg >> 8, reg, value };
	struct i2c_msg msg = { .addr = client->addr, .len = sizeof(data), .buf = data };
	int ret;

	ret = __i2c_transfer(client->adapter, &msg, 1);
	if (ret == 1)
		return 0;
	return ret < 0 ? ret : -EIO;
}

static int gc16b3c_write_word(struct i2c_client *client, u16 reg, u16 value)
{
	int ret;

	ret = gc16b3c_write_byte(client, reg, value >> 8);
	if (ret)
		return ret;
	return gc16b3c_write_byte(client, reg + 1, value & 0xff);
}

/* Caller holds stream_lock and the I2C segment. */
static int gc16b3c_apply_controls(struct i2c_client *client, struct gc16b3c *sensor)
{
	u16 exposure = sensor->exposure->cur.val;
	u16 gain = sensor->gain->cur.val;
	int ret;

	if (exposure != sensor->applied_exposure) {
		ret = gc16b3c_write_word(client, GC16B3C_EXPOSURE_REG, exposure);
		if (ret)
			return ret;
	}
	if (gain != sensor->applied_gain) {
		ret = gc16b3c_write_word(client, GC16B3C_GAIN_REG, gain);
		if (ret)
			return ret;
	}
	sensor->applied_exposure = exposure;
	sensor->applied_gain = gain;
	return 0;
}

static void gc16b3c_cleanup_error(struct device *dev, int *status, int ret)
{
	if (!ret)
		return;
	dev_err(dev, "power-off operation failed: %d\n", ret);
	if (!*status)
		*status = ret;
}

static int gc16b3c_power_off(struct device *dev, struct gc16b3c *sensor,
			     unsigned int rails, int status)
{
	gc16b3c_cleanup_error(dev, &status, gpiod_set_value_cansleep(sensor->reset, 1));
	while (rails) {
		rails--;
		gc16b3c_cleanup_error(dev, &status, regulator_disable(sensor->supplies[rails].consumer));
	}
	gc16b3c_cleanup_error(dev, &status,
			      pinctrl_select_state(sensor->pins, sensor->clock_off));
	clk_disable_unprepare(sensor->xclk);
	return status;
}

static int gc16b3c_power_on(struct device *dev, struct gc16b3c *sensor)
{
	static const unsigned int settle_us[] = {
		[GC16B3C_DOVDD] = 1000, [GC16B3C_DVDD] = 1000, [GC16B3C_AVDD] = 2000,
	};
	unsigned int rails = 0;
	int ret;

	/* Allow AVDD to settle after it was last driven low. */
	fsleep(10000);
	ret = clk_prepare_enable(sensor->xclk);
	if (ret)
		return ret;
	ret = pinctrl_select_state(sensor->pins, sensor->clock_on);
	if (ret) {
		dev_err(dev, "cannot enable MCLK pin: %d\n", ret);
		goto power_off;
	}
	fsleep(1000);
	ret = gpiod_set_value_cansleep(sensor->reset, 1);
	if (ret)
		goto power_off;
	fsleep(1000);

	for (; rails < ARRAY_SIZE(sensor->supplies); rails++) {
		ret = regulator_enable(sensor->supplies[rails].consumer);
		if (ret) {
			dev_err(dev, "cannot enable %s: %d\n", gc16b3c_supply_names[rails], ret);
			goto power_off;
		}
		fsleep(settle_us[rails]);
	}

	if (clk_get_rate(sensor->xclk) != GC16B3C_XCLK) {
		ret = -ERANGE;
		goto power_off;
	}
	ret = gpiod_set_value_cansleep(sensor->reset, 0);
	if (ret)
		goto power_off;
	fsleep(5000);
	return 0;

power_off:
	return gc16b3c_power_off(dev, sensor, rails, ret);
}

struct gc16b3c_bus_config {
	unsigned long timeout;
	int retries;
};

static bool gc16b3c_lock_bus(struct i2c_adapter *bus, struct gc16b3c_bus_config *saved)
{
	if (!i2c_trylock_bus(bus, I2C_LOCK_SEGMENT))
		return false;
	/* The MT65xx transfer timeout is normally two seconds. */
	saved->timeout = bus->timeout;
	saved->retries = bus->retries;
	bus->timeout = msecs_to_jiffies(20);
	bus->retries = 0;
	return true;
}

static void gc16b3c_unlock_bus(struct i2c_adapter *bus, const struct gc16b3c_bus_config *saved)
{
	bus->timeout = saved->timeout;
	bus->retries = saved->retries;
	i2c_unlock_bus(bus, I2C_LOCK_SEGMENT);
}

static int gc16b3c_identify(struct i2c_client *client, struct gc16b3c *sensor)
{
	struct gc16b3c_bus_config saved;
	struct device *dev = &client->dev;
	int ret;
	u8 high, low;

	ret = gc16b3c_power_on(dev, sensor);
	if (ret)
		return ret;
	if (!gc16b3c_lock_bus(client->adapter, &saved))
		return gc16b3c_power_off(dev, sensor, ARRAY_SIZE(sensor->supplies), -EBUSY);

	ret = gc16b3c_read_byte(client, 0x03f0, &high);
	if (ret)
		dev_err(dev, "chip ID register 0x03f0 read failed: %d\n", ret);
	else
		ret = gc16b3c_read_byte(client, 0x03f1, &low);
	gc16b3c_unlock_bus(client->adapter, &saved);
	if (ret) {
		dev_err(dev, "could not read chip ID: %d\n", ret);
	} else if (((high << 8) | low) != GC16B3C_CHIP_ID) {
		dev_err(dev, "unexpected chip ID 0x%02x%02x\n", high, low);
		ret = -ENODEV;
	}
	return gc16b3c_power_off(dev, sensor, ARRAY_SIZE(sensor->supplies), ret);
}

static int gc16b3c_write_table(struct i2c_client *client,
				const struct gc16b3c_reg *table, unsigned int count,
				ktime_t deadline, bool preview)
{
	unsigned int i;
	int ret;

	for (i = 0; i < count; i++) {
		if (ktime_after(ktime_get(), deadline))
			return -ETIMEDOUT;
		ret = gc16b3c_write_byte(client, table[i].reg, gc16b3c_mode_byte(&table[i], preview));
		if (ret) {
			dev_err(&client->dev, "sensor register %#06x failed: %d\n", table[i].reg, ret);
			return ret;
		}
	}
	return 0;
}

static int gc16b3c_program_mode(struct i2c_client *client, bool use_cold_skip,
				ktime_t deadline, bool preview)
{
	int ret;

	if (use_cold_skip && xchg(&skip_init_once, false)) {
		dev_info(&client->dev, "M3 cold-start trial: skipping vendor init once\n");
	} else {
		ret = gc16b3c_write_table(client, gc16b3c_init, ARRAY_SIZE(gc16b3c_init), deadline, false);
		if (ret)
			return ret;
	}
	return gc16b3c_write_table(client, gc16b3c_2304x1296,
				   ARRAY_SIZE(gc16b3c_2304x1296), deadline, preview);
}

static int gc16b3c_program_controls(struct i2c_client *client, struct gc16b3c *sensor)
{
	sensor->applied_exposure = GC16B3C_EXPOSURE_DEF;
	sensor->applied_gain = GC16B3C_GAIN_UNIT;
	return gc16b3c_apply_controls(client, sensor);
}

static int gc16b3c_write_mode(struct i2c_client *client, struct gc16b3c *sensor)
{
	ktime_t deadline = ktime_add_ms(ktime_get(), GC16B3C_MODE_TIMEOUT_MS);
	int ret = gc16b3c_program_mode(client, true, deadline, false);

	if (ret)
		return ret;
	if (ktime_after(ktime_get(), deadline))
		return -ETIMEDOUT;
	ret = gc16b3c_program_controls(client, sensor);
	if (ret)
		return ret;
	return gc16b3c_write_byte(client, GC16B3C_MODE_SELECT, GC16B3C_STREAMING);
}

static int gc16b3c_change_stream(struct v4l2_subdev *sd, bool enable,
				 unsigned int timeout_ms, ktime_t *started)
{
	struct gc16b3c *sensor = container_of(sd, struct gc16b3c, sd);
	struct i2c_client *client = v4l2_get_subdevdata(sd);
	struct gc16b3c_bus_config saved;
	int ret = 0;

	mutex_lock(&sensor->stream_lock);
	if (sensor->warm_owner) {
		ret = -EBUSY;
		goto unlock;
	}
	if (sensor->streaming == enable) {
		if (timeout_ms)
			ret = -EBUSY;
		goto unlock;
	}
	if (enable) {
		ret = gc16b3c_power_on(&client->dev, sensor);
		if (ret)
			goto unlock;
	}
	if (!gc16b3c_lock_bus(client->adapter, &saved)) {
		ret = -EBUSY;
		goto power_off;
	}
	if (enable)
		ret = gc16b3c_write_mode(client, sensor);
	else
		ret = gc16b3c_write_byte(client, GC16B3C_MODE_SELECT, GC16B3C_STANDBY);
	gc16b3c_unlock_bus(client->adapter, &saved);
	if (enable && !ret) {
		sensor->streaming = true;
		if (timeout_ms) {
			*started = ktime_get();
			sensor->trial_stop_error = 0;
			schedule_delayed_work(&sensor->trial_timeout, msecs_to_jiffies(timeout_ms));
		}
		goto unlock;
	}

power_off:
	sensor->streaming = false;
	ret = gc16b3c_power_off(&client->dev, sensor, ARRAY_SIZE(sensor->supplies), ret);
unlock:
	mutex_unlock(&sensor->stream_lock);
	return ret;
}

static void gc16b3c_trial_timeout(struct work_struct *work)
{
	struct gc16b3c *sensor = container_of(to_delayed_work(work),
					     struct gc16b3c, trial_timeout);

	sensor->trial_stop_error = gc16b3c_change_stream(&sensor->sd, false, 0, NULL);
}

static int gc16b3c_set_stream(struct v4l2_subdev *sd, int enable)
{
	struct gc16b3c *sensor = container_of(sd, struct gc16b3c, sd);

	if (!enable)
		cancel_delayed_work_sync(&sensor->trial_timeout);
	return gc16b3c_change_stream(sd, !!enable, 0, NULL);
}

static struct i2c_driver gc16b3c_i2c_driver;

int gc16b3c_trial_stream(struct i2c_client *client, unsigned int timeout_ms,
			ktime_t *started)
{
	struct v4l2_subdev *sd;
	struct gc16b3c *sensor;
	int ret;

	/* Caller holds the client device lock for the entire trial. */
	if (client->dev.driver != &gc16b3c_i2c_driver.driver)
		return -ENODEV;
	sd = i2c_get_clientdata(client);
	if (!sd)
		return -ENODEV;
	if (timeout_ms) {
		if (!started || (timeout_ms != CMF_STREAM_FIRST_MS &&
				 timeout_ms != CMF_STREAM_GATE_LIMIT_MS))
			return -EINVAL;
		return gc16b3c_change_stream(sd, true, timeout_ms, started);
	}

	sensor = container_of(sd, struct gc16b3c, sd);
	ret = gc16b3c_set_stream(sd, 0);
	return ret ?: sensor->trial_stop_error;
}
EXPORT_SYMBOL_GPL(gc16b3c_trial_stream);

/* Called with stream_lock held and the client device locked. */
static int gc16b3c_kick(struct i2c_client *client, struct gc16b3c *sensor)
{
	struct gc16b3c_bus_config saved;
	u16 exposure = sensor->exposure->cur.val;
	u16 gain = sensor->gain->cur.val;
	int ret = 0;

	if (!sensor->warm_powered || !sensor->streaming)
		return -EINVAL;

	if (exposure != sensor->applied_exposure || gain != sensor->applied_gain ||
	    sensor->control_failures) {
		if (!gc16b3c_lock_bus(client->adapter, &saved)) {
			ret = -EBUSY;
		} else {
			if (sensor->control_failures) {
				/* A partial write may have changed either hardware value. */
				ret = gc16b3c_write_word(client, GC16B3C_EXPOSURE_REG, exposure);
				if (!ret)
					ret = gc16b3c_write_word(client, GC16B3C_GAIN_REG, gain);
			} else {
				ret = gc16b3c_apply_controls(client, sensor);
			}
			gc16b3c_unlock_bus(client->adapter, &saved);
		}

		if (ret) {
			++sensor->control_failures;
			dev_warn_ratelimited(&client->dev, "stream control apply failed (%d), consecutive=%u\n",
					     ret, sensor->control_failures);
		} else {
			sensor->applied_exposure = exposure;
			sensor->applied_gain = gain;
			sensor->control_failures = 0;
			dev_info_ratelimited(&client->dev, "applied exposure=%u gain=%u on stream kick\n",
					     exposure, gain);
		}
	}
	mod_delayed_work(system_wq, &sensor->warm_watchdog,
			 msecs_to_jiffies(CMF_STREAM_FIRST_MS));
	return sensor->control_failures >= 30 ? ret : 0;
}

/*
 * Stage 105 F2.8 (option B): after a standby readback mismatch, re-read
 * MODE_SELECT three times about 10 ms apart and read the chip ID on the same
 * held bus, then log every value. This classifies the fault (a transitional
 * value settles to 0x80; a corrupted bus read also spoils the chip ID). The
 * result is unchanged: any mismatch still returns -EIO, so callers hold.
 */
static void gc16b3c_standby_diag(struct i2c_client *client, u8 first)
{
	u8 again[3] = { 0 }, high = 0, low = 0;
	int status[3], status_high, status_low, i;

	for (i = 0; i < ARRAY_SIZE(again); i++) {
		usleep_range(10000, 11000);
		status[i] = gc16b3c_read_byte(client, GC16B3C_MODE_SELECT, &again[i]);
	}
	status_high = gc16b3c_read_byte(client, 0x03f0, &high);
	status_low = gc16b3c_read_byte(client, 0x03f1, &low);
	dev_err(&client->dev,
		"standby diag first=%#04x reread=%#04x/%d,%#04x/%d,%#04x/%d chip_id=%02x%02x/%d/%d\n",
		first, again[0], status[0], again[1], status[1], again[2], status[2],
		high, low, status_high, status_low);
}

static int gc16b3c_check_standby(struct i2c_client *client)
{
	u8 mode;
	int ret;

	ret = gc16b3c_read_byte(client, GC16B3C_MODE_SELECT, &mode);
	if (ret)
		return ret;
	if (mode != GC16B3C_STANDBY) {
		gc16b3c_standby_diag(client, mode);
		return dev_err_probe(&client->dev, -EIO,
				     "standby readback %#02x\n", mode);
	}
	return 0;
}

/* stream_lock serializes the warm watchdog and threaded stream operations. */
static int gc16b3c_warm_mode(struct i2c_client *client, struct gc16b3c *sensor, bool enabled)
{
	struct gc16b3c_bus_config saved;
	int ret;

	if (!gc16b3c_lock_bus(client->adapter, &saved))
		return -EBUSY;
	ret = enabled ? gc16b3c_apply_controls(client, sensor) : 0;
	if (!ret)
		ret = gc16b3c_write_byte(client, GC16B3C_MODE_SELECT,
					 enabled ? GC16B3C_STREAMING : GC16B3C_STANDBY);
	if (!ret && !enabled)
		ret = gc16b3c_check_standby(client);
	gc16b3c_unlock_bus(client->adapter, &saved);
	return ret;
}

static int gc16b3c_warm_power_off(struct i2c_client *client, struct gc16b3c *sensor,
				  int ret)
{
	if (sensor->warm_powered) {
		ret = gc16b3c_power_off(&client->dev, sensor,
					ARRAY_SIZE(sensor->supplies), ret);
		sensor->warm_powered = false;
	}
	sensor->streaming = false;
	return ret;
}

static int gc16b3c_warm_prepare(struct i2c_client *client, struct gc16b3c *sensor,
				bool preview)
{
	struct gc16b3c_bus_config saved;
	int ret;

	ret = gc16b3c_power_on(&client->dev, sensor);
	if (ret)
		return ret;
	sensor->warm_powered = true;
	if (!gc16b3c_lock_bus(client->adapter, &saved))
		return gc16b3c_warm_power_off(client, sensor, -EBUSY);

	ret = gc16b3c_program_mode(client, false,
				    ktime_add_ms(ktime_get(), GC16B3C_MODE_TIMEOUT_MS), preview);
	if (!ret)
		ret = gc16b3c_write_byte(client, GC16B3C_MODE_SELECT, GC16B3C_STANDBY);
	if (!ret)
		ret = gc16b3c_check_standby(client);
	if (!ret)
		ret = gc16b3c_program_controls(client, sensor);
	gc16b3c_unlock_bus(client->adapter, &saved);
	if (ret)
		return gc16b3c_warm_power_off(client, sensor, ret);
	return 0;
}

static void gc16b3c_warm_watchdog(struct work_struct *work)
{
	struct gc16b3c *sensor = container_of(to_delayed_work(work),
					     struct gc16b3c, warm_watchdog);
	struct i2c_client *client = v4l2_get_subdevdata(&sensor->sd);
	int ret;

	mutex_lock(&sensor->stream_lock);
	if (sensor->warm_owner && sensor->streaming) {
		ret = gc16b3c_warm_mode(client, sensor, false);
		sensor->warm_error = gc16b3c_warm_power_off(client, sensor,
							  ret ?: -ETIMEDOUT);
		dev_err(&client->dev, "warm capture watchdog powered sensor down (%d)\n",
			sensor->warm_error);
	}
	mutex_unlock(&sensor->stream_lock);
}

static int gc16b3c_warm_action(struct i2c_client *client, const void *owner,
			       enum cmf_sensor_action action, ktime_t *started, bool preview)
{
	struct v4l2_subdev *sd;
	struct gc16b3c *sensor;
	int ret = 0;

	device_lock_assert(&client->dev);
	if (!owner || client->dev.driver != &gc16b3c_i2c_driver.driver)
		return -ENODEV;
	sd = i2c_get_clientdata(client);
	if (!sd)
		return -ENODEV;
	sensor = container_of(sd, struct gc16b3c, sd);

	mutex_lock(&sensor->stream_lock);
	if (action == CMF_SENSOR_PREPARE) {
		if (sensor->warm_owner || sensor->streaming) {
			ret = -EBUSY;
			goto unlock;
		}
		ret = gc16b3c_warm_prepare(client, sensor, preview);
		if (!ret) {
			sensor->warm_owner = owner;
			sensor->warm_error = 0;
		}
		goto unlock;
	}
	if (sensor->warm_owner != owner) {
		ret = -EPERM;
		goto unlock;
	}

	if (action == CMF_SENSOR_STANDBY || action == CMF_SENSOR_FINISH) {
		mutex_unlock(&sensor->stream_lock);
		cancel_delayed_work_sync(&sensor->warm_watchdog);
		mutex_lock(&sensor->stream_lock);
	}

	ret = sensor->warm_error;
	switch (action) {
	case CMF_SENSOR_STREAM_ON:
		if (ret)
			break;
		if (!started || !sensor->warm_powered || sensor->streaming) {
			ret = -EINVAL;
			break;
		}
		ret = gc16b3c_warm_mode(client, sensor, true);
		if (ret) {
			sensor->warm_error = gc16b3c_warm_power_off(client, sensor, ret);
			break;
		}
		sensor->streaming = true;
		sensor->control_failures = 0;
		*started = ktime_get();
		schedule_delayed_work(&sensor->warm_watchdog,
				      msecs_to_jiffies(CMF_STREAM_FIRST_MS));
		break;
	case CMF_SENSOR_KICK:
		if (!ret)
			ret = gc16b3c_kick(client, sensor);
		break;
	case CMF_SENSOR_STANDBY:
		if (!ret && sensor->streaming) {
			ret = gc16b3c_warm_mode(client, sensor, false);
			if (ret)
				sensor->warm_error = gc16b3c_warm_power_off(client, sensor, ret);
			else
				sensor->streaming = false;
		}
		break;
	case CMF_SENSOR_FINISH:
		if (sensor->streaming)
			ret = ret ?: gc16b3c_warm_mode(client, sensor, false);
		ret = gc16b3c_warm_power_off(client, sensor, ret);
		sensor->warm_owner = NULL;
		sensor->warm_error = 0;
		break;
	default:
		ret = -EINVAL;
	}
unlock:
	mutex_unlock(&sensor->stream_lock);
	return ret;
}
int gc16b3c_warm_capture(struct i2c_client *client, const void *owner,
			 enum cmf_sensor_action action, ktime_t *started)
{
	return gc16b3c_warm_action(client, owner, action, started, false);
}
EXPORT_SYMBOL_GPL(gc16b3c_warm_capture);

int gc16b3c_warm_prepare_preview(struct i2c_client *client, const void *owner)
{
	return gc16b3c_warm_action(client, owner, CMF_SENSOR_PREPARE, NULL, true);
}
EXPORT_SYMBOL_GPL(gc16b3c_warm_prepare_preview);

static const struct v4l2_subdev_video_ops gc16b3c_video_ops = {
	.s_stream = gc16b3c_set_stream,
};

static const struct v4l2_subdev_ops gc16b3c_ops = {
	.pad = &gc16b3c_pad_ops,
	.video = &gc16b3c_video_ops,
};

/* The V4L2 core caches the values under stream_lock for stream-on or kick. */
static int gc16b3c_set_ctrl(struct v4l2_ctrl *ctrl)
{
	return 0;
}

static const struct v4l2_ctrl_ops gc16b3c_ctrl_ops = {
	.s_ctrl = gc16b3c_set_ctrl,
};

static int gc16b3c_init_controls(struct gc16b3c *sensor)
{
	static const s64 link_frequencies[] = { GC16B3C_LINK_FREQ };
	const unsigned int hblank = GC16B3C_LINE_LENGTH - GC16B3C_WIDTH;
	const unsigned int vblank = GC16B3C_FRAME_LENGTH - GC16B3C_HEIGHT;
	struct v4l2_ctrl_handler *hdl = &sensor->ctrls;
	struct v4l2_ctrl *ctrl;
	int ret;

	ret = v4l2_ctrl_handler_init(hdl, 6);
	if (ret)
		return ret;
	hdl->lock = &sensor->stream_lock;
	sensor->exposure = v4l2_ctrl_new_std(hdl, &gc16b3c_ctrl_ops, V4L2_CID_EXPOSURE,
					    GC16B3C_EXPOSURE_MIN,
					    GC16B3C_FRAME_LENGTH - GC16B3C_EXPOSURE_MARGIN,
					    GC16B3C_EXPOSURE_STEP, GC16B3C_EXPOSURE_DEF);
	sensor->gain = v4l2_ctrl_new_std(hdl, &gc16b3c_ctrl_ops, V4L2_CID_ANALOGUE_GAIN,
					GC16B3C_GAIN_UNIT, GC16B3C_GAIN_MAX, 1,
					GC16B3C_GAIN_UNIT);
	ctrl = v4l2_ctrl_new_std(hdl, NULL, V4L2_CID_PIXEL_RATE,
				 GC16B3C_PIXEL_RATE, GC16B3C_PIXEL_RATE, 1, GC16B3C_PIXEL_RATE);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	ctrl = v4l2_ctrl_new_std(hdl, NULL, V4L2_CID_HBLANK, hblank, hblank, 1, hblank);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	ctrl = v4l2_ctrl_new_std(hdl, NULL, V4L2_CID_VBLANK, vblank, vblank, 1, vblank);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	ctrl = v4l2_ctrl_new_int_menu(hdl, NULL, V4L2_CID_LINK_FREQ, 0, 0, link_frequencies);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;
	if (hdl->error) {
		ret = hdl->error;
		v4l2_ctrl_handler_free(hdl);
		return ret;
	}

	sensor->sd.ctrl_handler = hdl;
	return 0;
}

static int gc16b3c_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct v4l2_fwnode_endpoint endpoint = { .bus_type = V4L2_MBUS_CSI2_DPHY };
	struct fwnode_handle *ep;
	struct gc16b3c *sensor;
	struct v4l2_subdev *sd;
	unsigned int i;
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -EOPNOTSUPP;
	ep = fwnode_graph_get_next_endpoint(dev_fwnode(dev), NULL);
	if (!ep)
		return -EINVAL;
	ret = v4l2_fwnode_endpoint_alloc_parse(ep, &endpoint);
	fwnode_handle_put(ep);
	if (ret)
		return ret;
	if (endpoint.bus.mipi_csi2.num_data_lanes != 4 || endpoint.nr_of_link_frequencies != 1 ||
	    endpoint.link_frequencies[0] != GC16B3C_LINK_FREQ)
		ret = -EINVAL;
	v4l2_fwnode_endpoint_free(&endpoint);
	if (ret)
		return ret;

	sensor = devm_kzalloc(dev, sizeof(*sensor), GFP_KERNEL);
	if (!sensor)
		return -ENOMEM;
	mutex_init(&sensor->stream_lock);
	INIT_DELAYED_WORK(&sensor->trial_timeout, gc16b3c_trial_timeout);
	INIT_DELAYED_WORK(&sensor->warm_watchdog, gc16b3c_warm_watchdog);
	sensor->xclk = devm_clk_get(dev, "xclk");
	if (IS_ERR(sensor->xclk))
		return dev_err_probe(dev, PTR_ERR(sensor->xclk), "missing xclk\n");
	sensor->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(sensor->reset))
		return dev_err_probe(dev, PTR_ERR(sensor->reset), "missing reset GPIO\n");
	for (i = 0; i < ARRAY_SIZE(sensor->supplies); i++)
		sensor->supplies[i].supply = gc16b3c_supply_names[i];
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(sensor->supplies), sensor->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "missing camera supplies\n");
	sensor->pins = devm_pinctrl_get(dev);
	if (IS_ERR(sensor->pins))
		return dev_err_probe(dev, PTR_ERR(sensor->pins), "missing camera pinctrl\n");
	sensor->clock_off = pinctrl_lookup_state(sensor->pins, PINCTRL_STATE_DEFAULT);
	if (IS_ERR(sensor->clock_off))
		return dev_err_probe(dev, PTR_ERR(sensor->clock_off), "missing idle pinctrl state\n");
	sensor->clock_on = pinctrl_lookup_state(sensor->pins, "mclk-active");
	if (IS_ERR(sensor->clock_on))
		return dev_err_probe(dev, PTR_ERR(sensor->clock_on), "missing active pinctrl state\n");

	ret = gc16b3c_identify(client, sensor);
	if (ret)
		return dev_err_probe(dev, ret, "sensor ID check failed\n");

	sd = &sensor->sd;
	v4l2_i2c_subdev_init(sd, client, &gc16b3c_ops);
	sd->internal_ops = &gc16b3c_internal_ops;
	sd->flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	sd->entity.function = MEDIA_ENT_F_CAM_SENSOR;
	ret = gc16b3c_init_controls(sensor);
	if (ret)
		return ret;
	sensor->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&sd->entity, 1, &sensor->pad);
	if (ret)
		goto free_controls;
	ret = v4l2_subdev_init_finalize(sd);
	if (ret)
		goto cleanup_entity;
	ep = fwnode_graph_get_next_endpoint(dev_fwnode(dev), NULL);
	ret = ep ? v4l2_async_subdev_endpoint_add(sd, ep) : -ENXIO;
	fwnode_handle_put(ep);
	if (ret)
		goto cleanup_subdev;
	ret = v4l2_async_register_subdev_sensor(sd);
	if (ret)
		goto cleanup_subdev;
	dev_info(dev, "GC16B3C ID %#04x verified; sensor powered off\n", GC16B3C_CHIP_ID);
	return 0;

cleanup_subdev:
	v4l2_subdev_cleanup(sd);
cleanup_entity:
	media_entity_cleanup(&sd->entity);
free_controls:
	v4l2_ctrl_handler_free(&sensor->ctrls);
	return ret;
}

static void gc16b3c_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct gc16b3c *sensor = container_of(sd, struct gc16b3c, sd);

	v4l2_async_unregister_subdev(sd);
	if (sensor->warm_owner) {
		int ret = gc16b3c_warm_capture(client, sensor->warm_owner, CMF_SENSOR_FINISH, NULL);

		if (ret)
			dev_err(&client->dev, "warm session teardown failed: %d\n", ret);
	}
	gc16b3c_set_stream(sd, 0);
	v4l2_ctrl_handler_free(&sensor->ctrls);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
}

static const struct of_device_id gc16b3c_of_match[] = {
	{ .compatible = "galaxycore,gc16b3c" },
	{ }
};
MODULE_DEVICE_TABLE(of, gc16b3c_of_match);

static struct i2c_driver gc16b3c_i2c_driver = {
	.driver = {
		.name = "gc16b3c",
		.of_match_table = gc16b3c_of_match,
		.suppress_bind_attrs = true,
	},
	.probe = gc16b3c_probe,
	.remove = gc16b3c_remove,
};
module_i2c_driver(gc16b3c_i2c_driver);

MODULE_DESCRIPTION("GalaxyCore GC16B3C CMOS sensor driver");
MODULE_LICENSE("GPL");
