// SPDX-License-Identifier: GPL-2.0-only
/*
 * Southchip SC76930 single-cell switching charger driver for TECNO Spark Go 1 (KL4).
 *
 * Register map and init sequence derived from KL4 vendor sc76930_charger.ko
 * and live register dumps:
 *   0x00: BIT(7) EN_HIZ, BIT(6) OTG_CONFIG, BIT(5) CHG_CONFIG, [4:0] IINDPM (100+n*100 mA)
 *   0x01: BIT(7) WD_RST, [5:0] ICHG (n*60 mA)
 *   0x02: [7:1] VREG (3856 + n*8 mV)
 *   0x03: DEV_ID (0x20)
 *   0x04: BIT(7)/BIT(5) cleared in hw_init, BIT(4) cleared on OTG enable, [3:2] DP, [1:0] DM
 *   0x07: [5:0] VINDPM (3900 + n*100 mV, default 0x07 = 4600 mV)
 *   0x0c/0x0d: unlock/timing values applied on enable_charging
 *   0xf5/0xf8: factory trim updates applied in hw_init
 */

#include <linux/bitfield.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/power_supply.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/of_regulator.h>
#include <linux/workqueue.h>

#define SC76930_REG_00		0x00
#define SC76930_REG_01		0x01
#define SC76930_REG_02		0x02
#define SC76930_REG_03		0x03
#define SC76930_REG_04		0x04
#define SC76930_REG_05		0x05
#define SC76930_REG_06		0x06
#define SC76930_REG_07		0x07
#define SC76930_REG_08		0x08
#define SC76930_REG_09		0x09
#define SC76930_REG_0A		0x0a
#define SC76930_REG_0B		0x0b
#define SC76930_REG_0C		0x0c
#define SC76930_REG_0D		0x0d
#define SC76930_REG_0E		0x0e
#define SC76930_REG_0F		0x0f
#define SC76930_REG_F5		0xf5
#define SC76930_REG_F8		0xf8

#define SC76930_EN_HIZ		BIT(7)
#define SC76930_OTG_CONFIG	BIT(6)
#define SC76930_CHG_CONFIG	BIT(5)
#define SC76930_IINDPM_MASK	GENMASK(4, 0)

#define SC76930_WD_RST		BIT(7)
#define SC76930_ICHG_MASK	GENMASK(5, 0)

#define SC76930_VREG_MASK	GENMASK(7, 1)
#define SC76930_VINDPM_MASK	GENMASK(5, 0)

#define SC76930_DEV_ID		0x20

#define SC76930_IINDPM_MIN_MA	100
#define SC76930_IINDPM_MAX_MA	3100
#define SC76930_IINDPM_STEP_MA	100

#define SC76930_ICHG_MAX_MA	3000
#define SC76930_ICHG_STEP_MA	60

#define SC76930_VREG_MIN_MV	3856
#define SC76930_VREG_MAX_MV	4450
#define SC76930_VREG_DEFAULT_MV	4400
#define SC76930_VREG_STEP_MV	8

#define SC76930_VINDPM_DEFAULT	0x07	/* 4600 mV */
#define SC76930_IINDPM_DEFAULT	500	/* Safe PC USB default */
#define SC76930_ICHG_DEFAULT	480	/* Matches stock KL4 dump [0x01]=0x48 */

#define SC76930_WDT_POLL_MS	15000

struct sc76930 {
	struct device *dev;
	struct regmap *regmap;
	struct gpio_desc *chg_en_gpio;
	struct power_supply *psy;
	struct regulator_dev *otg;
	struct delayed_work wdt_work;
	struct mutex lock;
	u8 last_regs[16];
	bool regs_valid;
	bool chg_enabled;
	bool otg_enabled;
	bool hiz_enabled;
	int fgu_cur_ua;
	int fgu_status;
	u32 vreg_mv;
};

static const struct regmap_config sc76930_regmap_cfg = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0xff,
	.cache_type = REGCACHE_NONE,
};

static int sc76930_set_iindpm_ua(struct sc76930 *chg, int ua)
{
	int ma = clamp(ua / 1000, SC76930_IINDPM_MIN_MA, SC76930_IINDPM_MAX_MA);
	unsigned int val = (ma - SC76930_IINDPM_MIN_MA) / SC76930_IINDPM_STEP_MA;

	return regmap_update_bits(chg->regmap, SC76930_REG_00,
				  SC76930_IINDPM_MASK,
				  FIELD_PREP(SC76930_IINDPM_MASK, val));
}

static int sc76930_get_iindpm_ua(struct sc76930 *chg, int *ua)
{
	unsigned int reg;
	int ret;

	ret = regmap_read(chg->regmap, SC76930_REG_00, &reg);
	if (ret)
		return ret;

	*ua = min_t(int,
		    (FIELD_GET(SC76930_IINDPM_MASK, reg) + 1) *
		    SC76930_IINDPM_STEP_MA * 1000,
		    SC76930_IINDPM_MAX_MA * 1000);
	return 0;
}

static int sc76930_set_ichg_ua(struct sc76930 *chg, int ua)
{
	int ma = clamp(ua / 1000, 0, SC76930_ICHG_MAX_MA);
	unsigned int val = min_t(unsigned int, ma / SC76930_ICHG_STEP_MA, 0x3f);

	return regmap_update_bits(chg->regmap, SC76930_REG_01,
				  SC76930_ICHG_MASK,
				  FIELD_PREP(SC76930_ICHG_MASK, val));
}

static int sc76930_get_ichg_ua(struct sc76930 *chg, int *ua)
{
	unsigned int reg;
	int ret;

	ret = regmap_read(chg->regmap, SC76930_REG_01, &reg);
	if (ret)
		return ret;

	*ua = FIELD_GET(SC76930_ICHG_MASK, reg) * SC76930_ICHG_STEP_MA * 1000;
	return 0;
}

static int sc76930_set_vreg_uv(struct sc76930 *chg, int uv)
{
	int mv = clamp(uv / 1000, SC76930_VREG_MIN_MV, SC76930_VREG_MAX_MV);
	unsigned int val = (mv - SC76930_VREG_MIN_MV) / SC76930_VREG_STEP_MV;
	int ret;

	ret = regmap_update_bits(chg->regmap, SC76930_REG_02,
				 SC76930_VREG_MASK,
				 FIELD_PREP(SC76930_VREG_MASK, val));
	if (!ret)
		chg->vreg_mv = SC76930_VREG_MIN_MV + val * SC76930_VREG_STEP_MV;
	return ret;
}

static int sc76930_get_vreg_uv(struct sc76930 *chg, int *uv)
{
	unsigned int reg;
	int ret;

	ret = regmap_read(chg->regmap, SC76930_REG_02, &reg);
	if (ret)
		return ret;

	*uv = (SC76930_VREG_MIN_MV +
	       FIELD_GET(SC76930_VREG_MASK, reg) * SC76930_VREG_STEP_MV) * 1000;
	return 0;
}

static int sc76930_set_hiz(struct sc76930 *chg, bool en)
{
	int ret;

	ret = regmap_update_bits(chg->regmap, SC76930_REG_00,
				 SC76930_EN_HIZ, en ? SC76930_EN_HIZ : 0);
	if (!ret)
		chg->hiz_enabled = en;
	return ret;
}

static int sc76930_set_charging(struct sc76930 *chg, bool en)
{
	int ret;

	/* Unlock/timing register updates matching vendor sc76930_enable_charging */
	regmap_update_bits(chg->regmap, SC76930_REG_0C, 0x38, 0x28);
	regmap_update_bits(chg->regmap, SC76930_REG_0C, 0x07, 0x05);
	ret = regmap_update_bits(chg->regmap, SC76930_REG_0D, 0x07, 0x05);
	if (ret)
		dev_warn(chg->dev, "failed to update unlock reg 0x0d: %d\n", ret);

	/*
	 * Stock hardware uses an active-low enable pin (ap_gpio 62):
	 * physical LOW enables charging, HIGH disables charging.
	 * DT marks it GPIO_ACTIVE_LOW so logical 1 enables.
	 */
	if (chg->chg_en_gpio)
		gpiod_set_value_cansleep(chg->chg_en_gpio, en ? 1 : 0);

	ret = regmap_update_bits(chg->regmap, SC76930_REG_00,
				 SC76930_CHG_CONFIG, en ? SC76930_CHG_CONFIG : 0);
	if (!ret)
		chg->chg_enabled = en;
	return ret;
}

static void sc76930_dump_regs_if_changed(struct sc76930 *chg, bool force)
{
	u8 regs[16];
	unsigned int val;
	bool changed = force || !chg->regs_valid;
	int i;

	for (i = 0; i < 16; i++) {
		if (regmap_read(chg->regmap, i, &val))
			return;
		regs[i] = val & 0xff;
		if (chg->regs_valid && regs[i] != chg->last_regs[i])
			changed = true;
	}

	memcpy(chg->last_regs, regs, sizeof(regs));
	chg->regs_valid = true;

	if (changed)
		dev_info(chg->dev,
			 "regs 00-0f: %16ph\n", regs);
}

static int sc76930_hw_init(struct sc76930 *chg)
{
	struct power_supply_battery_info *info;
	int vreg_uv = SC76930_VREG_DEFAULT_MV * 1000;
	int ret;

	if (!power_supply_get_battery_info(chg->psy, &info)) {
		if (info->constant_charge_voltage_max_uv > 0)
			vreg_uv = min(info->constant_charge_voltage_max_uv,
				      SC76930_VREG_DEFAULT_MV * 1000);
		power_supply_put_battery_info(chg->psy, info);
	}

	ret = regmap_update_bits(chg->regmap, SC76930_REG_04, 0x20, 0x00);
	if (ret)
		return ret;

	ret = regmap_update_bits(chg->regmap, SC76930_REG_01,
				 SC76930_WD_RST, SC76930_WD_RST);
	if (ret)
		return ret;

	ret = sc76930_set_vreg_uv(chg, vreg_uv);
	if (ret)
		return ret;

	ret = regmap_update_bits(chg->regmap, SC76930_REG_07,
				 SC76930_VINDPM_MASK, SC76930_VINDPM_DEFAULT);
	if (ret)
		return ret;

	ret = sc76930_set_iindpm_ua(chg, SC76930_IINDPM_DEFAULT * 1000);
	if (ret)
		return ret;

	ret = sc76930_set_ichg_ua(chg, SC76930_ICHG_DEFAULT * 1000);
	if (ret)
		return ret;

	ret = regmap_update_bits(chg->regmap, SC76930_REG_04, 0x80, 0x00);
	if (ret)
		return ret;

	/* Factory trim updates from vendor sc76930_charger_hw_init */
	regmap_update_bits(chg->regmap, SC76930_REG_F8, 0xe0, 0x60);
	regmap_update_bits(chg->regmap, SC76930_REG_F5, 0x60, 0x20);

	ret = sc76930_set_hiz(chg, false);
	if (ret)
		return ret;

	return sc76930_set_charging(chg, true);
}

static void sc76930_wdt_work(struct work_struct *work)
{
	struct sc76930 *chg = container_of(to_delayed_work(work),
					   struct sc76930, wdt_work);
	struct power_supply *fgu;
	union power_supply_propval val;
	int cur_ua = 0;
	int ret;

	/*
	 * Query fuel-gauge CURRENT_NOW outside chg->lock to avoid lock
	 * inversion with sc27xx_fgu_get_status(), which calls our STATUS prop.
	 */
	fgu = power_supply_get_by_name("sc27xx-fgu");
	if (fgu) {
		if (!power_supply_get_property(fgu, POWER_SUPPLY_PROP_CURRENT_NOW, &val))
			cur_ua = val.intval;
		power_supply_put(fgu);
	}

	mutex_lock(&chg->lock);
	ret = regmap_update_bits(chg->regmap, SC76930_REG_01,
				 SC76930_WD_RST, SC76930_WD_RST);
	if (ret)
		dev_warn_ratelimited(chg->dev, "watchdog kick failed: %d\n", ret);

	chg->fgu_cur_ua = cur_ua;
	sc76930_dump_regs_if_changed(chg, false);
	mutex_unlock(&chg->lock);

	power_supply_changed(chg->psy);
	schedule_delayed_work(&chg->wdt_work, msecs_to_jiffies(SC76930_WDT_POLL_MS));
}

static int sc76930_otg_enable(struct regulator_dev *rdev)
{
	struct sc76930 *chg = rdev_get_drvdata(rdev);
	int ret;

	mutex_lock(&chg->lock);
	ret = regmap_update_bits(chg->regmap, SC76930_REG_00,
				 SC76930_EN_HIZ, 0);
	if (ret)
		goto out;
	ret = regmap_update_bits(chg->regmap, SC76930_REG_00,
				 SC76930_OTG_CONFIG | SC76930_CHG_CONFIG,
				 SC76930_OTG_CONFIG);
	if (ret)
		goto out;
	ret = regmap_update_bits(chg->regmap, SC76930_REG_04, 0x10, 0x00);
	if (!ret) {
		chg->otg_enabled = true;
		chg->hiz_enabled = false;
	}
out:
	mutex_unlock(&chg->lock);
	return ret;
}

static int sc76930_otg_disable(struct regulator_dev *rdev)
{
	struct sc76930 *chg = rdev_get_drvdata(rdev);
	int ret;

	mutex_lock(&chg->lock);
	ret = regmap_update_bits(chg->regmap, SC76930_REG_00,
				 SC76930_OTG_CONFIG, 0);
	if (!ret) {
		chg->otg_enabled = false;
		if (chg->chg_enabled)
			regmap_update_bits(chg->regmap, SC76930_REG_00,
					   SC76930_CHG_CONFIG,
					   SC76930_CHG_CONFIG);
	}
	mutex_unlock(&chg->lock);
	return ret;
}

static int sc76930_otg_is_enabled(struct regulator_dev *rdev)
{
	struct sc76930 *chg = rdev_get_drvdata(rdev);
	unsigned int val;
	int ret;

	ret = regmap_read(chg->regmap, SC76930_REG_00, &val);
	if (ret)
		return ret;
	return !!(val & SC76930_OTG_CONFIG);
}

static const struct regulator_ops sc76930_otg_ops = {
	.enable = sc76930_otg_enable,
	.disable = sc76930_otg_disable,
	.is_enabled = sc76930_otg_is_enabled,
};

static const struct regulator_desc sc76930_otg_desc = {
	.name = "otg-vbus",
	.of_match = "usb-otg-vbus",
	.regulators_node = NULL,
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
	.ops = &sc76930_otg_ops,
	.fixed_uV = 5000000,
	.n_voltages = 1,
};

static enum power_supply_property sc76930_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_USB_TYPE,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE,
};

static int sc76930_get_property(struct power_supply *psy,
				enum power_supply_property psp,
				union power_supply_propval *val)
{
	struct sc76930 *chg = power_supply_get_drvdata(psy);
	int ret = 0;

	mutex_lock(&chg->lock);
	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = (!chg->otg_enabled && !chg->hiz_enabled &&
			       chg->chg_enabled && chg->fgu_cur_ua > 0);
		break;
	case POWER_SUPPLY_PROP_STATUS:
		if (chg->otg_enabled || chg->hiz_enabled)
			val->intval = POWER_SUPPLY_STATUS_DISCHARGING;
		else if (!chg->chg_enabled)
			val->intval = POWER_SUPPLY_STATUS_NOT_CHARGING;
		else if (chg->fgu_cur_ua > 0)
			val->intval = POWER_SUPPLY_STATUS_CHARGING;
		else
			val->intval = POWER_SUPPLY_STATUS_DISCHARGING;
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		val->intval = POWER_SUPPLY_HEALTH_GOOD;
		break;
	case POWER_SUPPLY_PROP_USB_TYPE:
		val->intval = (chg->fgu_cur_ua > 0) ?
			      POWER_SUPPLY_USB_TYPE_SDP :
			      POWER_SUPPLY_USB_TYPE_UNKNOWN;
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		ret = sc76930_get_iindpm_ua(chg, &val->intval);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		ret = sc76930_get_ichg_ua(chg, &val->intval);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
		ret = sc76930_get_vreg_uv(chg, &val->intval);
		break;
	default:
		ret = -EINVAL;
		break;
	}
	mutex_unlock(&chg->lock);
	return ret;
}

static int sc76930_set_property(struct power_supply *psy,
				enum power_supply_property psp,
				const union power_supply_propval *val)
{
	struct sc76930 *chg = power_supply_get_drvdata(psy);
	int ret;

	mutex_lock(&chg->lock);
	switch (psp) {
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		ret = sc76930_set_iindpm_ua(chg, val->intval);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		ret = sc76930_set_ichg_ua(chg, val->intval);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
		ret = sc76930_set_vreg_uv(chg, val->intval);
		break;
	default:
		ret = -EINVAL;
		break;
	}
	mutex_unlock(&chg->lock);
	return ret;
}

static int sc76930_prop_writeable(struct power_supply *psy,
				  enum power_supply_property psp)
{
	return psp == POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT ||
	       psp == POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT ||
	       psp == POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE;
}

static const struct power_supply_desc sc76930_psy_desc = {
	.name = "sc76930-charger",
	.type = POWER_SUPPLY_TYPE_USB,
	.usb_types = BIT(POWER_SUPPLY_USB_TYPE_UNKNOWN) |
		     BIT(POWER_SUPPLY_USB_TYPE_SDP) |
		     BIT(POWER_SUPPLY_USB_TYPE_CDP) |
		     BIT(POWER_SUPPLY_USB_TYPE_DCP),
	.properties = sc76930_props,
	.num_properties = ARRAY_SIZE(sc76930_props),
	.get_property = sc76930_get_property,
	.set_property = sc76930_set_property,
	.property_is_writeable = sc76930_prop_writeable,
};

static ssize_t registers_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct sc76930 *chg = dev_get_drvdata(dev);
	unsigned int val;
	int i, len = 0;

	for (i = 0; i < 16; i++) {
		if (regmap_read(chg->regmap, i, &val))
			return -EIO;
		len += sysfs_emit_at(buf, len, "0x%02x: 0x%02x\n", i, val & 0xff);
	}
	return len;
}
static DEVICE_ATTR_RO(registers);

static ssize_t charge_enable_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	struct sc76930 *chg = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", chg->chg_enabled);
}

static ssize_t charge_enable_store(struct device *dev,
				   struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct sc76930 *chg = dev_get_drvdata(dev);
	bool en;
	int ret;

	ret = kstrtobool(buf, &en);
	if (ret)
		return ret;

	mutex_lock(&chg->lock);
	ret = sc76930_set_charging(chg, en);
	mutex_unlock(&chg->lock);
	power_supply_changed(chg->psy);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(charge_enable);

static struct attribute *sc76930_attrs[] = {
	&dev_attr_registers.attr,
	&dev_attr_charge_enable.attr,
	NULL,
};
ATTRIBUTE_GROUPS(sc76930);

static int sc76930_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct power_supply_config psy_cfg = {};
	struct regulator_config reg_cfg = {};
	struct sc76930 *chg;
	unsigned int dev_id;
	int ret;

	struct device_node *otg_np;

	chg = devm_kzalloc(dev, sizeof(*chg), GFP_KERNEL);
	if (!chg)
		return -ENOMEM;

	chg->dev = dev;
	mutex_init(&chg->lock);
	INIT_DELAYED_WORK(&chg->wdt_work, sc76930_wdt_work);
	i2c_set_clientdata(client, chg);

	chg->regmap = devm_regmap_init_i2c(client, &sc76930_regmap_cfg);
	if (IS_ERR(chg->regmap))
		return PTR_ERR(chg->regmap);

	ret = regmap_read(chg->regmap, SC76930_REG_03, &dev_id);
	if (ret)
		return dev_err_probe(dev, ret, "failed to read dev_id\n");

	if (dev_id != SC76930_DEV_ID)
		return dev_err_probe(dev, -ENODEV,
				     "unexpected dev_id 0x%02x (expected 0x%02x)\n",
				     dev_id, SC76930_DEV_ID);

	chg->chg_en_gpio = devm_gpiod_get_optional(dev, "chg-enable",
						   GPIOD_OUT_HIGH);
	if (IS_ERR(chg->chg_en_gpio))
		return dev_err_probe(dev, PTR_ERR(chg->chg_en_gpio),
				     "failed to get chg-enable gpio\n");

	psy_cfg.drv_data = chg;
	psy_cfg.fwnode = dev_fwnode(dev);
	chg->psy = devm_power_supply_register(dev, &sc76930_psy_desc, &psy_cfg);
	if (IS_ERR(chg->psy))
		return dev_err_probe(dev, PTR_ERR(chg->psy),
				     "failed to register power_supply\n");

	mutex_lock(&chg->lock);
	ret = sc76930_hw_init(chg);
	if (ret) {
		mutex_unlock(&chg->lock);
		return dev_err_probe(dev, ret, "hw_init failed\n");
	}
	sc76930_dump_regs_if_changed(chg, true);
	mutex_unlock(&chg->lock);

	otg_np = of_get_child_by_name(dev->of_node, "usb-otg-vbus");
	if (otg_np) {
		reg_cfg.dev = dev;
		reg_cfg.driver_data = chg;
		reg_cfg.of_node = otg_np;
		chg->otg = devm_regulator_register(dev, &sc76930_otg_desc, &reg_cfg);
		of_node_put(otg_np);
		if (IS_ERR(chg->otg))
			dev_warn(dev, "failed to register otg-vbus regulator: %ld\n",
				 PTR_ERR(chg->otg));
	}

	schedule_delayed_work(&chg->wdt_work, msecs_to_jiffies(2000));
	dev_info(dev, "SC76930 charger ready (dev_id=0x%02x, vreg=%umV, iindpm=%dmA, ichg=%dmA)\n",
		 dev_id, chg->vreg_mv, SC76930_IINDPM_DEFAULT, SC76930_ICHG_DEFAULT);
	return 0;
}

static void sc76930_remove(struct i2c_client *client)
{
	struct sc76930 *chg = i2c_get_clientdata(client);

	cancel_delayed_work_sync(&chg->wdt_work);
}

static void sc76930_shutdown(struct i2c_client *client)
{
	struct sc76930 *chg = i2c_get_clientdata(client);

	cancel_delayed_work_sync(&chg->wdt_work);
	regmap_update_bits(chg->regmap, SC76930_REG_00, SC76930_OTG_CONFIG, 0);
}

static const struct of_device_id sc76930_of_match[] = {
	{ .compatible = "southchip,sc76930-charger" },
	{ .compatible = "sc76930_chg" },
	{ }
};
MODULE_DEVICE_TABLE(of, sc76930_of_match);

static const struct i2c_device_id sc76930_i2c_id[] = {
	{ "sc76930_chg" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, sc76930_i2c_id);

static struct i2c_driver sc76930_driver = {
	.driver = {
		.name = "sc76930-charger",
		.of_match_table = sc76930_of_match,
		.dev_groups = sc76930_groups,
	},
	.probe = sc76930_probe,
	.remove = sc76930_remove,
	.shutdown = sc76930_shutdown,
	.id_table = sc76930_i2c_id,
};
module_i2c_driver(sc76930_driver);

MODULE_DESCRIPTION("Southchip SC76930 charger driver");
MODULE_LICENSE("GPL");
