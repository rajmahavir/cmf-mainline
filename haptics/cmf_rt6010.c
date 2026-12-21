// SPDX-License-Identifier: GPL-2.0-only
/* CMF Phone 1 (Tetris, original motor). Register sequence derived from
 * Nothing's GPL drivers/misc/haptic/{rt6010,haptic_drv}.c.
 * The device tree has no node for the chip: the module creates the I2C client
 * at bus 0, address 0x5f itself, only on a "nothing,tetris" machine. The chip
 * is already powered by the bootloader; no GPIO is driven.
 */
#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>

#define FW "cmf/haptic_config.bin"
#define STATUS 0x05
#define PLAY 0x12
#define GAIN 0x20
#define PROTECTION BIT(0)
#define DONE BIT(3)
#define TRY(expr) do { int rc_ = (expr); if (rc_) return rc_; } while (0)

struct motor {
	struct regmap *map;
	struct delayed_work work;
	u8 level;
	bool blocked, playing, fault;
	unsigned long deadline;
	unsigned int starts, stops, completions, faults;
};

/* Read factory trim only. Never issue an efuse programming operation. */
static int trim(struct regmap *r)
{
	unsigned int i, v, ef = 0;
	static const struct reg_sequence setup[] = {
		{0x51, 3}, {0x51, 1}, {0x55, 1}, {0x56, 5},
		{0x57, 8}, {0x2a, 0x0b}, {0x50, 6}, {0x58, 0x58},
		{0x59, 0x1c}, {0x5a, 0x2c}, {0x5b, 3}, {0x5d, 0x1c},
	};

	TRY(regmap_write(r, 2, 1));
	usleep_range(2000, 3000);
	for (i = 0; i < 4; i++) {
		TRY(regmap_write(r, 0x68, i));
		TRY(regmap_write(r, 0x69, 2));
		TRY(regmap_read_poll_timeout(r, 0x69, v, !(v & 2), 20, 5000));
		TRY(regmap_read(r, 0x67, &v));
		ef |= v << (8 * i);
	}
	if ((ef >> 30) != 2)
		return -ENODEV;
	TRY(regmap_read(r, 0x5e, &v));
	TRY(regmap_write(r, 0x5e, (v & 0x4f) | ((ef >> 2) & 128) | ((ef >> 4) & 16)));
	TRY(regmap_write(r, 0x5f, ((ef & 15) << 4) | ((ef >> 4) & 15)));
	TRY(regmap_write(r, 0x60, ((ef >> 10) & 255) ^ 128));
	return regmap_multi_reg_write(r, setup, ARRAY_SIZE(setup));
}

static int ram(struct regmap *r, unsigned int addr, const u8 *data, int len)
{
	u8 msg[33] = {0x0a};
	struct i2c_client *c = to_i2c_client(regmap_get_device(r));

	while (len) {
		int n = min(len, 32), ret;

		TRY(regmap_write(r, 9, addr >> 8));
		TRY(regmap_write(r, 8, addr & 255));
		memcpy(msg + 1, data, n);
		ret = i2c_master_send(c, msg, n + 1);
		if (ret != n + 1)
			return ret < 0 ? ret : -EIO;
		data += n;
		addr += n;
		len -= n;
	}
	return 0;
}

static int program(struct regmap *r, const struct firmware *fw)
{
	static const u32 header[] = {0x6b, 0x6c, 0x600, 817, 0x400, 0x420,
				      0x200, 0x300, 0, 127, 8, 327};
	static const struct reg_sequence settings[] = {
		{7, 8}, {0x1f, 4}, {0x1e, 0}, {0x1d, 4}, {0x1c, 0x20},
		{0x0d, 2}, {0x0c, 0}, {0x0f, 3}, {0x0e, 0},
		{GAIN, 0}, {0x2e, 3}, {0x2d, 0x31}, {0x11, 1},
	};
	/* Finite repetitions of vendor wave zero, never the infinite loop. */
	static const u8 list[] = {1, 0, 8, 0, 0, 0};
	unsigned int i, id;

	if (fw->size != 375)
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(header); i++)
		if (get_unaligned_le32(fw->data + 4 * i) != header[i])
			return -EINVAL;
	TRY(regmap_read(r, 0, &id));
	if (id != 0x6b)
		return -ENODEV;
	TRY(trim(r));
	TRY(regmap_multi_reg_write(r, settings, ARRAY_SIZE(settings)));
	TRY(ram(r, 0x420, fw->data + sizeof(header), 327));
	return ram(r, 0x400, list, sizeof(list));
}

static int setup_chip(struct device *dev)
{
	struct motor *m = dev_get_drvdata(dev);
	const struct firmware *fw;
	int ret;

	TRY(request_firmware(&fw, FW, dev));
	ret = program(m->map, fw);
	release_firmware(fw);
	return ret;
}

static void stop(struct motor *m)
{
	int ret = regmap_write(m->map, PLAY, 0);

	if (regmap_write(m->map, GAIN, 0) || ret) {
		m->fault = true;
		m->faults++;
	}
	if (m->playing)
		m->stops++;
	m->playing = false;
}

static void play_work(struct work_struct *work)
{
	struct motor *m = container_of(to_delayed_work(work), struct motor, work);
	unsigned int status;
	u8 level = READ_ONCE(m->level);

	if (READ_ONCE(m->blocked) || m->fault)
		return;
	if (regmap_read(m->map, STATUS, &status) || (status & PROTECTION))
		goto fault;
	if (status & DONE)
		m->completions++;
	if (!level || (m->playing && time_after_eq(jiffies, m->deadline))) {
		stop(m);
		return;
	}
	if (regmap_write(m->map, GAIN, level))
		goto fault;
	if (!m->playing || (status & DONE)) {
		if (regmap_write(m->map, PLAY, 1))
			goto fault;
		if (!m->playing)
			m->deadline = jiffies + msecs_to_jiffies(1500);
		m->playing = true;
		m->starts++;
	}
	/* A concurrent zero-level request must take priority over the poll. */
	schedule_delayed_work(&m->work, msecs_to_jiffies(10));
	return;
fault:
	m->fault = true;
	m->faults++;
	stop(m);
	dev_err(regmap_get_device(m->map), "playback disabled after controller fault\n");
}

static int rumble(struct input_dev *input, void *data, struct ff_effect *effect)
{
	struct motor *m = input_get_drvdata(input);
	unsigned int mag = max(effect->u.rumble.strong_magnitude,
			       effect->u.rumble.weak_magnitude);

	if (READ_ONCE(m->blocked) || READ_ONCE(m->fault))
		return 0;
	WRITE_ONCE(m->level, DIV_ROUND_UP(mag * 88U, 65535));
	mod_delayed_work(system_percpu_wq, &m->work, 0);
	return 0;
}

static ssize_t stats_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct motor *m = dev_get_drvdata(dev);

	return sysfs_emit(buf, "starts=%u stops=%u done=%u faults=%u playing=%u blocked=%u\n",
		READ_ONCE(m->starts), READ_ONCE(m->stops), READ_ONCE(m->completions),
		READ_ONCE(m->faults), READ_ONCE(m->playing), READ_ONCE(m->blocked));
}
static DEVICE_ATTR_RO(stats);

static void quiesce(void *data)
{
	struct motor *m = data;

	WRITE_ONCE(m->blocked, true);
	cancel_delayed_work_sync(&m->work);
	WRITE_ONCE(m->level, 0);
	stop(m);
}

static int probe(struct i2c_client *c)
{
	struct device *dev = &c->dev;
	static const struct regmap_config cfg = {
		.reg_bits = 8, .val_bits = 8, .max_register = 0x6b,
	};
	struct motor *m;
	struct input_dev *input;

	m = devm_kzalloc(dev, sizeof(*m), GFP_KERNEL);
	if (!m)
		return -ENOMEM;
	m->map = devm_regmap_init_i2c(c, &cfg);
	if (IS_ERR(m->map))
		return PTR_ERR(m->map);
	i2c_set_clientdata(c, m);
	INIT_DELAYED_WORK(&m->work, play_work);
	TRY(setup_chip(dev));
	TRY(devm_add_action_or_reset(dev, quiesce, m));
	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;
	input->name = "CMF RT6010 haptics";
	input->id.bustype = BUS_I2C;
	input_set_capability(input, EV_FF, FF_RUMBLE);
	input_set_drvdata(input, m);
	TRY(input_ff_create_memless(input, NULL, rumble));
	TRY(input_register_device(input));
	return device_create_file(dev, &dev_attr_stats);
}

static void remove_client(struct i2c_client *c)
{
	device_remove_file(&c->dev, &dev_attr_stats);
}

static void shutdown_motor(struct i2c_client *c)
{
	quiesce(i2c_get_clientdata(c));
}

static int suspend_motor(struct device *dev)
{
	quiesce(dev_get_drvdata(dev));
	return 0;
}
static int resume_motor(struct device *dev)
{
	struct motor *m = dev_get_drvdata(dev);

	TRY(setup_chip(dev));
	WRITE_ONCE(m->blocked, false);
	return 0;
}
static DEFINE_SIMPLE_DEV_PM_OPS(pm, suspend_motor, resume_motor);
static const struct i2c_device_id ids[] = { {"cmf_rt6010", 0}, {} };
static struct i2c_driver driver = {
	.driver = { .name = "cmf_rt6010", .pm = pm_sleep_ptr(&pm) },
	.shutdown = shutdown_motor, .probe = probe, .remove = remove_client, .id_table = ids,
};
static struct i2c_client *client;

static int __init cmf_init(void)
{
	struct i2c_board_info info = { I2C_BOARD_INFO("cmf_rt6010", 0x5f) };
	struct i2c_adapter *bus;
	int ret;

	if (!of_machine_is_compatible("nothing,tetris"))
		return -ENODEV;
	bus = i2c_get_adapter(0);
	if (!bus)
		return -ENODEV;
	ret = i2c_add_driver(&driver);
	if (ret)
		goto out;
	client = i2c_new_client_device(bus, &info);
	if (IS_ERR(client) || client->dev.driver != &driver.driver) {
		ret = IS_ERR(client) ? PTR_ERR(client) : -ENODEV;
		if (!IS_ERR(client))
			i2c_unregister_device(client);
		i2c_del_driver(&driver);
	}
out:
	i2c_put_adapter(bus);
	return ret;
}
static void __exit cmf_exit(void)
{
	i2c_unregister_device(client);
	i2c_del_driver(&driver);
}
module_init(cmf_init);
module_exit(cmf_exit);
MODULE_FIRMWARE(FW);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("CMF Phone 1 RT6010 force feedback");
