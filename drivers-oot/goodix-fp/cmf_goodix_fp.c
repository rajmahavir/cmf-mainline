// SPDX-License-Identifier: GPL-2.0
/*
 * CMF Phone 1 (Nothing "Tetris", MT6878) Goodix G3T fingerprint
 * board-control driver.
 *
 * The under-display optical sensor sits on SPI1, but the Goodix trusted
 * application in the Trustonic TEE owns the SPI transfers, the image and
 * the matching. The normal world only has to:
 *   - switch the MT6369 VFP 3.3 V supply and the reset line,
 *   - keep the SPI1 clocks and pins ready while the TA uses the bus,
 *   - turn the sensor interrupt (GPIO18/EINT18, rising edge) into a
 *     netlink message for the vendor HAL,
 *   - pass screen, UI (illumination) and touch events to the HAL.
 *
 * This is a clean implementation of that interface: /dev/goodix_fp with
 * the 'g' ioctls the stock HAL calls, and netlink protocol 29. UI and
 * touch events come from userspace through sysfs, because the mainline
 * display and touch drivers have no vendor notifier chains.
 *
 * No SPI transfers, images or templates pass through this driver.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/netlink.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <net/net_namespace.h>
#include <net/netlink.h>
#include <net/sock.h>

#include "cmf_goodix_fp.h"

#define CMF_GF_RESET_LOW_MS	5
#define CMF_GF_POWER_SETTLE_MS	15
#define CMF_GF_RESET_SETTLE_MS	60

/*
 * Stock powers the sensor and its SPI clock at probe and leaves both on, and
 * the HAL relies on that: the Goodix TA in the TEE may talk to the sensor
 * before the HAL issues GF_IOC_ENABLE_POWER. Keep the same default.
 */
static bool power_at_probe = true;
module_param(power_at_probe, bool, 0444);
MODULE_PARM_DESC(power_at_probe, "Power the sensor and SPI clock at probe, as stock does (default: on)");

struct cmf_gf {
	struct device *dev;
	struct miscdevice misc;
	struct regulator *vfp;
	struct gpio_desc *reset;
	struct clk *spi_clk;
	struct clk *spi_sel;
	struct input_dev *input;
	struct sock *nl_sk;
	int irq;

	struct mutex lock;		/* power, clock, irq and open state */
	bool powered;
	bool clk_on;
	bool irq_requested;
	bool irq_enabled;
	unsigned int open_count;

	spinlock_t nl_lock;		/* nl_portid */
	u32 nl_portid;

	atomic_t irq_count;
};

/* netlink_kernel_create() has no private pointer; one sensor per phone. */
static struct cmf_gf *cmf_gf_dev;

/* ------------------------------------------------------------------ */
/* netlink                                                            */

static void cmf_gf_nl_send(struct cmf_gf *gf, u8 cmd, const void *extra,
			   size_t extra_len)
{
	size_t len = CMF_GF_NL_MSG_LEN + extra_len;
	struct nlmsghdr *nlh;
	struct sk_buff *skb;
	u32 portid;
	u8 *msg;

	spin_lock(&gf->nl_lock);
	portid = gf->nl_portid;
	spin_unlock(&gf->nl_lock);
	if (!gf->nl_sk || !portid)
		return;

	skb = nlmsg_new(len, GFP_KERNEL);
	if (!skb)
		return;

	nlh = nlmsg_put(skb, 0, 0, 0, len, 0);
	if (!nlh) {
		kfree_skb(skb);
		return;
	}
	NETLINK_CB(skb).portid = 0;
	NETLINK_CB(skb).dst_group = 0;

	msg = nlmsg_data(nlh);
	memset(msg, 0, len);
	msg[0] = cmd;
	if (extra_len)
		memcpy(msg + 1, extra, extra_len);

	if (netlink_unicast(gf->nl_sk, skb, portid, MSG_DONTWAIT) < 0)
		dev_dbg(gf->dev, "netlink cmd %u not delivered\n", cmd);
}

/* Any message from the HAL registers its socket as the event receiver. */
static void cmf_gf_nl_recv(struct sk_buff *skb)
{
	struct cmf_gf *gf = cmf_gf_dev;

	if (!gf || skb->len < NLMSG_HDRLEN)
		return;

	spin_lock(&gf->nl_lock);
	gf->nl_portid = NETLINK_CB(skb).portid;
	spin_unlock(&gf->nl_lock);
	dev_dbg(gf->dev, "netlink receiver is port %u\n", gf->nl_portid);
}

/* ------------------------------------------------------------------ */
/* board controls                                                     */

static void cmf_gf_hw_reset(struct cmf_gf *gf, unsigned int settle_ms)
{
	gpiod_set_value_cansleep(gf->reset, 1);
	msleep(CMF_GF_RESET_LOW_MS);
	gpiod_set_value_cansleep(gf->reset, 0);
	if (settle_ms)
		msleep(settle_ms);
}

static int cmf_gf_power(struct cmf_gf *gf, bool on)
{
	int ret;

	if (on == gf->powered)
		return 0;

	if (on) {
		gpiod_set_value_cansleep(gf->reset, 1);
		ret = regulator_enable(gf->vfp);
		if (ret) {
			dev_err(gf->dev, "VFP enable failed: %d\n", ret);
			return ret;
		}
		msleep(CMF_GF_POWER_SETTLE_MS);
		gpiod_set_value_cansleep(gf->reset, 0);
	} else {
		gpiod_set_value_cansleep(gf->reset, 1);
		ret = regulator_disable(gf->vfp);
		if (ret) {
			dev_err(gf->dev, "VFP disable failed: %d\n", ret);
			return ret;
		}
	}
	gf->powered = on;
	return 0;
}

static int cmf_gf_spi_clk(struct cmf_gf *gf, bool on)
{
	int ret;

	if (on == gf->clk_on)
		return 0;

	if (on) {
		ret = clk_prepare_enable(gf->spi_sel);
		if (ret)
			return ret;
		ret = clk_prepare_enable(gf->spi_clk);
		if (ret) {
			clk_disable_unprepare(gf->spi_sel);
			return ret;
		}
	} else {
		clk_disable_unprepare(gf->spi_clk);
		clk_disable_unprepare(gf->spi_sel);
	}
	gf->clk_on = on;
	return 0;
}

static void cmf_gf_irq_enable(struct cmf_gf *gf, bool on)
{
	if (!gf->irq_requested || on == gf->irq_enabled)
		return;
	if (on)
		enable_irq(gf->irq);
	else
		disable_irq(gf->irq);
	gf->irq_enabled = on;
}

static irqreturn_t cmf_gf_irq_thread(int irq, void *data)
{
	struct cmf_gf *gf = data;

	atomic_inc(&gf->irq_count);
	cmf_gf_nl_send(gf, GF_NETLINK_IRQ, NULL, 0);
	return IRQ_HANDLED;
}

static int cmf_gf_irq_request(struct cmf_gf *gf)
{
	int ret;

	if (gf->irq_requested)
		return 0;

	/* Trigger type comes from the device tree (rising edge). */
	ret = request_threaded_irq(gf->irq, NULL, cmf_gf_irq_thread,
				   IRQF_ONESHOT | IRQF_NO_AUTOEN,
				   "goodix_fp_irq", gf);
	if (ret)
		return ret;
	gf->irq_requested = true;
	gf->irq_enabled = false;
	return 0;
}

static void cmf_gf_irq_free(struct cmf_gf *gf)
{
	if (!gf->irq_requested)
		return;
	cmf_gf_irq_enable(gf, false);
	free_irq(gf->irq, gf);
	gf->irq_requested = false;
}

static const unsigned int cmf_gf_keymap[] = {
	[GF_KEY_HOME]	= KEY_HOMEPAGE,
	[GF_KEY_POWER]	= KEY_POWER,
	[GF_KEY_MENU]	= KEY_MENU,
	[GF_KEY_BACK]	= KEY_BACK,
	[GF_KEY_CAMERA]	= KEY_CAMERA,
};

/* ------------------------------------------------------------------ */
/* character device                                                   */

static long cmf_gf_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct cmf_gf *gf = container_of(file->private_data, struct cmf_gf, misc);
	void __user *uarg = (void __user *)arg;
	struct cmf_gf_chip_info info;
	struct cmf_gf_key_event key;
	u8 route = CMF_GF_NETLINK_PROTO;
	u8 fw = 0;
	long ret = 0;

	if (_IOC_TYPE(cmd) != GF_IOC_MAGIC)
		return -ENOTTY;

	mutex_lock(&gf->lock);
	switch (cmd) {
	case GF_IOC_INIT:
		if (copy_to_user(uarg, &route, sizeof(route))) {
			ret = -EFAULT;
			break;
		}
		ret = cmf_gf_irq_request(gf);
		break;
	case GF_IOC_EXIT:
		cmf_gf_irq_free(gf);
		break;
	case GF_IOC_RESET:
		cmf_gf_hw_reset(gf, CMF_GF_RESET_SETTLE_MS);
		break;
	case GF_IOC_ENABLE_IRQ:
		cmf_gf_irq_enable(gf, true);
		break;
	case GF_IOC_DISABLE_IRQ:
		cmf_gf_irq_enable(gf, false);
		break;
	case GF_IOC_ENABLE_SPI_CLK:
		/* The argument (a speed hint) is ignored, as on stock. */
		ret = cmf_gf_spi_clk(gf, true);
		break;
	case GF_IOC_DISABLE_SPI_CLK:
		ret = cmf_gf_spi_clk(gf, false);
		break;
	case GF_IOC_ENABLE_POWER:
		ret = cmf_gf_power(gf, true);
		break;
	case GF_IOC_DISABLE_POWER:
		ret = cmf_gf_power(gf, false);
		break;
	case GF_IOC_INPUT_KEY_EVENT:
		if (copy_from_user(&key, uarg, sizeof(key))) {
			ret = -EFAULT;
			break;
		}
		if (key.key && key.key < ARRAY_SIZE(cmf_gf_keymap) &&
		    cmf_gf_keymap[key.key]) {
			input_report_key(gf->input, cmf_gf_keymap[key.key],
					 !!key.value);
			input_sync(gf->input);
		}
		break;
	case GF_IOC_ENTER_SLEEP_MODE:
		break;
	case GF_IOC_GET_FW_INFO:
		if (copy_to_user(uarg, &fw, sizeof(fw)))
			ret = -EFAULT;
		break;
	case GF_IOC_REMOVE:
		/* Stock tears the device down here; keep it, just go idle. */
		cmf_gf_irq_free(gf);
		cmf_gf_spi_clk(gf, false);
		cmf_gf_power(gf, false);
		break;
	case GF_IOC_CHIP_INFO:
		if (copy_from_user(&info, uarg, sizeof(info))) {
			ret = -EFAULT;
			break;
		}
		dev_info(gf->dev, "HAL chip info: vendor 0x%02x mode 0x%02x op 0x%02x\n",
			 info.vendor_id, info.mode, info.operation);
		break;
	case GF_IOC_NAV_EVENT:
		break;
	default:
		/* REE transfers (15-17) and anything unknown. */
		ret = -ENOTTY;
		break;
	}
	mutex_unlock(&gf->lock);

	return ret;
}

static int cmf_gf_open(struct inode *inode, struct file *file)
{
	struct cmf_gf *gf = container_of(file->private_data, struct cmf_gf, misc);

	mutex_lock(&gf->lock);
	gf->open_count++;
	mutex_unlock(&gf->lock);
	return nonseekable_open(inode, file);
}

static int cmf_gf_release(struct inode *inode, struct file *file)
{
	struct cmf_gf *gf = container_of(file->private_data, struct cmf_gf, misc);

	/*
	 * As stock: only mask the interrupt. Power, clock and the requested IRQ
	 * stay, so a restarted HAL finds the sensor as it left it.
	 */
	mutex_lock(&gf->lock);
	gf->open_count--;
	cmf_gf_irq_enable(gf, false);
	mutex_unlock(&gf->lock);
	return 0;
}

static const struct file_operations cmf_gf_fops = {
	.owner		= THIS_MODULE,
	.open		= cmf_gf_open,
	.release	= cmf_gf_release,
	.unlocked_ioctl	= cmf_gf_ioctl,
	.compat_ioctl	= compat_ptr_ioctl,
};

/* ------------------------------------------------------------------ */
/* sysfs: state, and events the vendor kernel got from notifier chains */

/* misc_register() sets the class device's drvdata to the miscdevice. */
static struct cmf_gf *cmf_gf_from_dev(struct device *dev)
{
	return container_of((struct miscdevice *)dev_get_drvdata(dev),
			    struct cmf_gf, misc);
}

static ssize_t state_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct cmf_gf *gf = cmf_gf_from_dev(dev);

	return sysfs_emit(buf, "power=%d clk=%d irq=%s irq_count=%d listener=%d\n",
			  gf->powered, gf->clk_on,
			  !gf->irq_requested ? "free" :
			  gf->irq_enabled ? "on" : "off",
			  atomic_read(&gf->irq_count), gf->nl_portid != 0);
}
static DEVICE_ATTR_RO(state);

/*
 * Write one of:
 *   screen_on | screen_off
 *   ui_ready | ui_gone            (illumination shown / hidden)
 *   finger_down X Y | finger_up X Y
 */
static ssize_t event_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct cmf_gf *gf = cmf_gf_from_dev(dev);
	struct cmf_gf_coord c = {};
	struct cmf_gf_ui ui = {};
	char name[16];

	if (sscanf(buf, "%15s %d %d", name, &c.x, &c.y) < 1)
		return -EINVAL;

	if (!strcmp(name, "screen_on")) {
		cmf_gf_nl_send(gf, GF_NETLINK_SCREEN_ON, NULL, 0);
	} else if (!strcmp(name, "screen_off")) {
		cmf_gf_nl_send(gf, GF_NETLINK_SCREEN_OFF, NULL, 0);
	} else if (!strcmp(name, "ui_ready")) {
		ui.hbm_status = 1;
		ui.ui_status = 1;
		cmf_gf_nl_send(gf, GF_NETLINK_UI_READY, &ui, sizeof(ui));
	} else if (!strcmp(name, "ui_gone")) {
		cmf_gf_nl_send(gf, GF_NETLINK_UI_DISAPPEAR, &ui, sizeof(ui));
	} else if (!strcmp(name, "finger_down")) {
		cmf_gf_nl_send(gf, GF_NETLINK_FINGER_DOWN, &c, sizeof(c));
	} else if (!strcmp(name, "finger_up")) {
		cmf_gf_nl_send(gf, GF_NETLINK_FINGER_UP, &c, sizeof(c));
	} else {
		return -EINVAL;
	}
	return count;
}
static DEVICE_ATTR_WO(event);

static struct attribute *cmf_gf_attrs[] = {
	&dev_attr_state.attr,
	&dev_attr_event.attr,
	NULL,
};
ATTRIBUTE_GROUPS(cmf_gf);

/* ------------------------------------------------------------------ */
/* probe                                                              */

static int cmf_gf_probe(struct platform_device *pdev)
{
	struct netlink_kernel_cfg nl_cfg = { .input = cmf_gf_nl_recv };
	struct device *dev = &pdev->dev;
	struct cmf_gf *gf;
	unsigned int i;
	int ret;

	if (cmf_gf_dev)
		return -EBUSY;

	gf = devm_kzalloc(dev, sizeof(*gf), GFP_KERNEL);
	if (!gf)
		return -ENOMEM;
	gf->dev = dev;
	mutex_init(&gf->lock);
	spin_lock_init(&gf->nl_lock);
	atomic_set(&gf->irq_count, 0);

	gf->vfp = devm_regulator_get(dev, "vfp");
	if (IS_ERR(gf->vfp))
		return dev_err_probe(dev, PTR_ERR(gf->vfp), "no VFP supply\n");
	ret = regulator_set_voltage(gf->vfp, 3300000, 3300000);
	if (ret)
		return dev_err_probe(dev, ret, "cannot set VFP to 3.3 V\n");

	/* Hold the sensor in reset until it is powered. */
	gf->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(gf->reset))
		return dev_err_probe(dev, PTR_ERR(gf->reset), "no reset GPIO\n");

	gf->spi_clk = devm_clk_get_optional(dev, "spi");
	if (IS_ERR(gf->spi_clk))
		return dev_err_probe(dev, PTR_ERR(gf->spi_clk), "no SPI clock\n");
	gf->spi_sel = devm_clk_get_optional(dev, "sel");
	if (IS_ERR(gf->spi_sel))
		return dev_err_probe(dev, PTR_ERR(gf->spi_sel), "no SPI mux\n");

	gf->irq = platform_get_irq(pdev, 0);
	if (gf->irq < 0)
		return gf->irq;

	gf->input = devm_input_allocate_device(dev);
	if (!gf->input)
		return -ENOMEM;
	gf->input->name = "gf-keys";
	for (i = 0; i < ARRAY_SIZE(cmf_gf_keymap); i++)
		if (cmf_gf_keymap[i])
			input_set_capability(gf->input, EV_KEY, cmf_gf_keymap[i]);
	ret = input_register_device(gf->input);
	if (ret)
		return ret;

	platform_set_drvdata(pdev, gf);
	cmf_gf_dev = gf;

	gf->nl_sk = netlink_kernel_create(&init_net, CMF_GF_NETLINK_PROTO, &nl_cfg);
	if (!gf->nl_sk) {
		ret = dev_err_probe(dev, -ENOMEM, "netlink %d unavailable\n",
				    CMF_GF_NETLINK_PROTO);
		goto err_dev;
	}

	gf->misc.minor = MISC_DYNAMIC_MINOR;
	gf->misc.name = CMF_GF_DEV_NAME;
	gf->misc.fops = &cmf_gf_fops;
	gf->misc.parent = dev;
	gf->misc.groups = cmf_gf_groups;
	if (power_at_probe) {
		ret = cmf_gf_power(gf, true);
		if (!ret)
			ret = cmf_gf_spi_clk(gf, true);
		if (ret) {
			dev_err_probe(dev, ret, "cannot power the sensor\n");
			goto err_power;
		}
	}

	ret = misc_register(&gf->misc);
	if (ret)
		goto err_power;

	dev_info(dev, "Goodix board control ready (sensor %s, TEE owns SPI1)\n",
		 gf->powered ? "on" : "off");
	return 0;

err_power:
	cmf_gf_spi_clk(gf, false);
	cmf_gf_power(gf, false);
	netlink_kernel_release(gf->nl_sk);
err_dev:
	cmf_gf_dev = NULL;
	return ret;
}

static void cmf_gf_remove(struct platform_device *pdev)
{
	struct cmf_gf *gf = platform_get_drvdata(pdev);

	misc_deregister(&gf->misc);
	mutex_lock(&gf->lock);
	cmf_gf_irq_free(gf);
	cmf_gf_spi_clk(gf, false);
	cmf_gf_power(gf, false);
	mutex_unlock(&gf->lock);
	netlink_kernel_release(gf->nl_sk);
	cmf_gf_dev = NULL;
}

static const struct of_device_id cmf_gf_of_match[] = {
	{ .compatible = "nothing,tetris-goodix-fp" },
	{ }
};
MODULE_DEVICE_TABLE(of, cmf_gf_of_match);

static struct platform_driver cmf_gf_driver = {
	.probe = cmf_gf_probe,
	.remove = cmf_gf_remove,
	.driver = {
		.name = "cmf-goodix-fp",
		.of_match_table = cmf_gf_of_match,
	},
};
module_platform_driver(cmf_gf_driver);

MODULE_DESCRIPTION("CMF Phone 1 Goodix fingerprint board control (TEE sensor)");
MODULE_LICENSE("GPL");
