// SPDX-License-Identifier: GPL-2.0
// CMF Phone 1 MT6375 source-only session. No PD, role swaps or auto-rearm.
// Register fields from Nothing MT6375 nt_supply/mt6375-charger.c and tcpc_mt6375.c.
#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/of.h>
#include <linux/usb/role.h>
#include <linux/power_supply.h>
#include <linux/delay.h>
#include <linux/reboot.h>
#include <linux/suspend.h>
#include <linux/workqueue.h>
#define LOG "cmf-source: "
#define CC_ROLE 0x1a
#define CC_STATUS 0x1d
#define TC_POWER 0x1e
#define TC_FAULT 0x1f
#define TC_MTST 0x9f
#define RD_BOTH 0x0a
#define RP_DEFAULT 0x05
#define CHG 0x20
#define OTG_EN BIT(2)
#define VSEL 0x31
#define ISEL 0x32
#define HM 0x07
#define rd i2c_smbus_read_byte_data
#define wr i2c_smbus_write_byte_data

static struct i2c_client *pmu, *tc;
static struct usb_role_switch *sw;
static struct power_supply *bat;
static DEFINE_MUTEX(lock);
static bool active, advertised, dirty, stopping;
static int pin, original_sys=-1;
static int seconds;
module_param(seconds, int, 0400);
module_param(active, bool, 0444);
static unsigned long deadline, next_check;
static struct field { u8 reg, mask, value, saved; } fields[] = {
    {0x21,0xc0,0}, {0x35,3,3}, {0x40,0xc0,0xc0}, {0x29,0x80,0},
    {VSEL,0x3f,26}, /* 4.85 V + (26-20)*25 mV */
    {ISEL,7,0}, /* 500 mA */
};

static int update(u8 reg, u8 mask, u8 val)
{
    int x=rd(pmu,reg);
    if (x<0) return x;
    if ((x&mask)==val) return 0;
    if (wr(pmu,reg,(x&~mask)|val)<0) return -EIO;
    x=rd(pmu,reg);
    return x>=0 && (x&mask)==val ? 0 : -EIO;
}

static int config_boost(bool enable)
{
    int i, x, ret=0;
    if (wr(pmu,HM,0x69)<0) { wr(pmu,HM,0); return -EIO; }
    if (enable) {
        for (i=0;i<ARRAY_SIZE(fields);i++) {
            x=rd(pmu,fields[i].reg);
            if (x<0) { ret=x; goto out; }
            fields[i].saved=x&fields[i].mask;
        }
        dirty=true;
    }
    for (i=0;i<ARRAY_SIZE(fields);i++) {
        struct field *f=&fields[i];
        if (update(f->reg,f->mask,enable?f->value:f->saved)) {
            ret=-EIO;
            if (enable) break;
        }
    }
out:
    if (wr(pmu,HM,0)<0) ret=-EIO;
    return ret;
}

static bool battery_ok(void)
{
    union power_supply_propval val;
    if (power_supply_get_property(bat,POWER_SUPPLY_PROP_CAPACITY,&val) || val.intval<20)
        return false;
    return !power_supply_get_property(bat,POWER_SUPPLY_PROP_VOLTAGE_NOW,&val) &&
           val.intval>=3600000 && val.intval<4600000;
}

static bool clean_port(void)
{
    int f=rd(tc,TC_FAULT), st=rd(tc,TC_MTST);
    return f>=0 && !(f&0x7f) && st>=0 && !(st&BIT(2)) &&
        usb_role_switch_get_role(sw)==USB_ROLE_HOST;
}

static int vbus_mv(void)
{
    u8 v[2];
    /* Last VBUS conversion, refreshed every five seconds by the CMF battery driver. */
    if (i2c_smbus_read_i2c_block_data(pmu,0xbe,2,v)!=2) return -EIO;
    return ((v[0]<<8)|v[1])*25;
}

static bool unpowered(void)
{
    int mv=vbus_mv(), power=rd(tc,TC_POWER), st=rd(tc,TC_MTST);
    return clean_port() && mv>=0 && mv<800 && st>=0 && (st&BIT(1)) && !(st&BIT(5)) &&
           power==8 && rd(tc,0x90)==3;
}

/* Exactly one Rd, with Ra or open on the opposite pin. */
static int orientation(int cc)
{
    if (cc==2 || cc==6) return 1;
    if (cc==8 || cc==9) return 2;
    return 0;
}

static bool attached(void)
{
    return rd(tc,CC_ROLE)==RP_DEFAULT && orientation(rd(tc,CC_STATUS))==pin;
}

static int off(void)
{
    int i;
    if (dirty) {
        for (i=0;i<5;i++) {
            if (!update(CHG,OTG_EN,0)) break;
            msleep(5);
        }
        if (i==5) { pr_crit(LOG "cannot verify VBUS off\n"); return -EIO; }
        active=false;
        msleep(25);
        if (config_boost(false)) return -EIO;
        dirty=false;
    }
    if (advertised) {
        if (wr(tc,CC_ROLE,RD_BOTH)<0 || rd(tc,CC_ROLE)!=RD_BOTH) return -EIO;
        advertised=false;
    }
    if (original_sys>=0) {
        if (wr(tc,0x8f,original_sys)<0 || rd(tc,0x8f)!=original_sys) return -EIO;
        original_sys=-1;
    }
    return 0;
}

static void monitor(struct work_struct *);
static DECLARE_DELAYED_WORK(watch,monitor);
static void monitor(struct work_struct *unused)
{
    int cc, p, s, r, mv;
    mutex_lock(&lock);
    if (stopping) goto stop;
    cc=rd(tc,CC_STATUS);
    p=rd(tc,TC_POWER);
    s=rd(pmu,CHG);
    r=rd(pmu,0x34);
    if (orientation(cc)!=pin || p<0 || !(p&4) || s<0 || !(s&OTG_EN) || r<0 || (r&15)!=15 ||
        !clean_port() || rd(tc,CC_ROLE)!=RP_DEFAULT ||
        (seconds && time_after_eq(jiffies,deadline))) {
        pr_info(LOG "stopping cc=%x power=%x chg=%x state=%x\n",cc,p,s,r);
        goto stop;
    }
    if (time_after_eq(jiffies,next_check)) {
        mv=vbus_mv();
        if (!battery_ok() || mv<4600 || mv>5350) {
            pr_warn(LOG "supply check failed, VBUS %d mV\n",mv);
            goto stop;
        }
        next_check=jiffies+HZ;
    }
    schedule_delayed_work(&watch,msecs_to_jiffies(25));
    goto done;
stop:
    stopping=true;
    if (off()) {
        pr_err_ratelimited(LOG "retrying port restoration\n");
        schedule_delayed_work(&watch,msecs_to_jiffies(25));
    } else pr_info(LOG "output disabled, sink restored\n");
done:
    mutex_unlock(&lock);
}

static int on(void)
{
    int i, x;
    if (seconds<0 || seconds>3600 || rd(tc,0)!=0xcf || rd(tc,1)!=0x29 ||
        rd(tc,2)!=0x75 || rd(tc,3)!=0x63 || rd(pmu,0)!=0x72 ||
        rd(tc,CC_ROLE)!=RD_BOTH) return -ENODEV;
    x=rd(pmu,CHG);
    if (x<0 || (x&OTG_EN) || !battery_ok() || !clean_port() || rd(tc,TC_POWER)!=8) return -EBUSY;
    x=rd(tc,0x8f);
    if (x!=0x12 && x!=0x32) return -ENODEV;
    original_sys=x;
    if (wr(tc,0x8f,x|BIT(5))<0) return -EIO;
    msleep(55);
    if (rd(tc,0x8f)!=(x|BIT(5)) || !unpowered() || rd(tc,CC_STATUS)!=0x10) return -EBUSY;
    advertised=true;
    if (wr(tc,CC_ROLE,RP_DEFAULT)<0) return -EIO;
    for (i=0;i<120;i++) {
        msleep(20);
        if (!unpowered()) return -EBUSY;
        pin=orientation(rd(tc,CC_STATUS));
        if (pin) break;
    }
    if (i==120) {
        pr_info(LOG "no single Rd (cc=%x)\n",pin);
        return -ENOTCONN;
    }
    for (i=0;i<7;i++) {
        msleep(20);
        if (!attached() || !unpowered()) return -EBUSY;
    }
    if (config_boost(true)) return -EIO;
    if (!attached() || !unpowered()) return -EBUSY;
    if (update(CHG,OTG_EN,OTG_EN)) return -EIO;
    for (i=0;i<25;i++) {
        msleep(8);
        if (!attached() || !clean_port()) return -ENODEV;
        x=rd(tc,TC_POWER);
        if (x<0) return -EIO;
        if (x&4) break;
    }
    if (i==25) return -ETIMEDOUT;
    next_check=jiffies+7*HZ;
    deadline=jiffies+seconds*HZ;
    active=true;
    pr_info(LOG "5V 500mA session, cc=%x, deadline seconds=%d\n",pin,seconds);
    schedule_delayed_work(&watch,msecs_to_jiffies(25));
    return 0;
}

static void stop(void)
{
    int n;
    mutex_lock(&lock);
    stopping=true;
    for (n=0;n<6 && off();n++) msleep(15);
    if (dirty || advertised || original_sys>=0) pr_crit(LOG "restore incomplete\n");
    mutex_unlock(&lock);
    cancel_delayed_work_sync(&watch);
}

static int reboot_cb(struct notifier_block *b,unsigned long event,void *data)
{
    stop();
    return NOTIFY_OK;
}
static int sleep_cb(struct notifier_block *b,unsigned long event,void *data)
{
    if (event==PM_SUSPEND_PREPARE || event==PM_HIBERNATION_PREPARE) {
        if (!READ_ONCE(stopping) || READ_ONCE(dirty)) return NOTIFY_BAD;
    }
    return NOTIFY_OK;
}
static struct notifier_block reboot_nb={.notifier_call=reboot_cb};
static struct notifier_block sleep_nb={.notifier_call=sleep_cb};

static int __init start(void)
{
    struct device *dev;
    struct device_node *np;
    int ret=-ENODEV;
    np=of_find_node_by_path("/soc@0/usb0@11201000");
    if (!np) return ret;
    sw=usb_role_switch_find_by_fwnode(of_fwnode_handle(np));
    of_node_put(np);
    if (IS_ERR_OR_NULL(sw)) return ret;
    bat=power_supply_get_by_name("cmf-battery");
    if (!bat) goto release_sw;
    dev=bus_find_device_by_name(&i2c_bus_type,NULL,"5-0034");
    if (!dev) goto release_bat;
    pmu=i2c_verify_client(dev);
    if (!pmu || strcmp(pmu->name,"dummy")) goto release_pmu;
    tc=i2c_new_dummy_device(pmu->adapter,0x4e);
    if (IS_ERR(tc)) {ret=PTR_ERR(tc); goto release_pmu;}
    ret=register_pm_notifier(&sleep_nb);
    if (ret) goto release_tc;
    ret=register_reboot_notifier(&reboot_nb);
    if (ret) goto release_pm;
    mutex_lock(&lock);
    ret=stopping ? -ESHUTDOWN : on();
    mutex_unlock(&lock);
    if (!ret) return 0;
    pr_warn(LOG "start refused (%d), restoring port\n",ret);
    unregister_reboot_notifier(&reboot_nb);
    stop();
release_pm:
    unregister_pm_notifier(&sleep_nb);
release_tc:
    i2c_unregister_device(tc);
release_pmu:
    put_device(dev);
release_bat:
    power_supply_put(bat);
release_sw:
    usb_role_switch_put(sw);
    return ret;
}

static void __exit finish(void)
{
    unregister_reboot_notifier(&reboot_nb);
    stop();
    unregister_pm_notifier(&sleep_nb);
    i2c_unregister_device(tc);
    put_device(&pmu->dev);
    power_supply_put(bat);
    usb_role_switch_put(sw);
}
module_init(start);
module_exit(finish);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("CMF 104k USB2 MT6375 manual USB source session");
