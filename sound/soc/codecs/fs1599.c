// SPDX-License-Identifier: GPL-2.0-only
/*
 * Foursemi FS1599 I2C speaker PA driver for TECNO Spark Go 1 (KL4).
 *
 * Register sequences decoded directly from KL4 vendor snd-soc-fs1599.ko
 * and vendor/firmware/fs1599.fsm (all 10 reg_common + 14 Music scene 0x0001
 * bitfield writes per device address: 0x34 = bottom-right, 0x35 = top-left).
 */

#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/regmap.h>
#include <sound/soc.h>

#define FS1599_REG_DEVID	0x0e
#define FS1599_REG_SYSCTRL	0x10
#define FS1599_REG_DACCTRL	0x11
#define FS1599_REG_ACCKEY	0x1f
#define FS1599_REG_OTP_PGM	0xc0

#define FS1599_DEVID_VAL	0x0003
#define FS1599_ACCKEY_UNLOCK	0xca91

struct fs1599_bf_entry {
	u8 reg;
	u8 bf;		/* [7:4] = len-1 (0xf = full 16-bit write), [3:0] = pos */
	u16 val;
};

struct fs1599_priv {
	struct device *dev;
	struct regmap *regmap;
	struct mutex lock;
	u8 addr;
	bool enabled;
};

static const struct regmap_config fs1599_regmap_cfg = {
	.reg_bits = 8,
	.val_bits = 16,
	.reg_format_endian = REGMAP_ENDIAN_BIG,
	.val_format_endian = REGMAP_ENDIAN_BIG,
	.max_register = 0xff,
	.cache_type = REGCACHE_NONE,
};

/* reg_common from fs1599.fsm (identical for 0x34 and 0x35) */
static const struct fs1599_bf_entry fs1599_common_init[] = {
	{ 0x3e, 0xf0, 0x8500 },
	{ 0x3f, 0xf0, 0x9100 },
	{ 0x58, 0xf0, 0x8250 },
	{ 0x59, 0xf0, 0x884f },
	{ 0x5a, 0xf0, 0x80cd },
	{ 0x5b, 0xf0, 0x2108 },
	{ 0x1f, 0xf0, FS1599_ACCKEY_UNLOCK },
	{ 0xd7, 0xf0, 0x0420 },
	{ 0x1f, 0xf0, 0x0000 },
	{ 0xbc, 0xe0, 0x113e },
};

/* scene_mask = 0x0001 (Music) for 0x34 (bottom main speaker) */
static const struct fs1599_bf_entry fs1599_scene_music_34[] = {
	{ 0x28, 0x1e, 0x0000 },
	{ 0x21, 0xf0, 0x0413 },
	{ 0x22, 0x28, 0x0000 },
	{ 0x23, 0xf0, 0x0030 },
	{ 0x18, 0xf0, 0x000c },
	{ 0x3f, 0x0f, 0x0000 },
	{ 0xbc, 0x0f, 0x0000 },
	{ 0x1f, 0xf0, FS1599_ACCKEY_UNLOCK },
	{ 0x58, 0xf0, 0x8350 },
	{ 0x59, 0xf0, 0x084f },
	{ 0x19, 0x40, 0x000b },
	{ 0x5a, 0xf0, 0x80db },
	{ 0x5b, 0xf0, 0x2108 },
	{ 0x1f, 0xf0, 0x0000 },
};

/* scene_mask = 0x0001 (Music) for 0x35 (top secondary speaker) */
static const struct fs1599_bf_entry fs1599_scene_music_35[] = {
	{ 0x28, 0x1e, 0x0000 },
	{ 0x21, 0xf0, 0x0213 },
	{ 0x22, 0x28, 0x0000 },
	{ 0x23, 0xf0, 0x0030 },
	{ 0x18, 0xf0, 0x0008 },
	{ 0x3f, 0x0f, 0x0000 },
	{ 0xbc, 0x0f, 0x0000 },
	{ 0x1f, 0xf0, FS1599_ACCKEY_UNLOCK },
	{ 0x58, 0xf0, 0x8250 },
	{ 0x59, 0xf0, 0x084f },
	{ 0x19, 0x40, 0x000a },
	{ 0x5a, 0xf0, 0x80db },
	{ 0x5b, 0xf0, 0x2108 },
	{ 0x1f, 0xf0, 0x0000 },
};

static int fs1599_write_bf(struct fs1599_priv *priv,
			   const struct fs1599_bf_entry *e)
{
	u8 pos = e->bf & 0x0f;
	u8 len = (e->bf >> 4) & 0x0f;
	u16 mask;

	if (len == 0x0f)
		return regmap_write(priv->regmap, e->reg, e->val);

	mask = (u16)(GENMASK(len, 0) << pos);
	return regmap_update_bits(priv->regmap, e->reg, mask,
				  (e->val << pos) & mask);
}

static int fs1599_write_seq(struct fs1599_priv *priv,
			    const struct fs1599_bf_entry *seq, size_t n)
{
	size_t i;
	int ret;

	for (i = 0; i < n; i++) {
		ret = fs1599_write_bf(priv, &seq[i]);
		if (ret)
			return ret;
	}
	return 0;
}

static int fs1599_apply_scene(struct fs1599_priv *priv)
{
	if (priv->addr == 0x35)
		return fs1599_write_seq(priv, fs1599_scene_music_35,
					ARRAY_SIZE(fs1599_scene_music_35));

	return fs1599_write_seq(priv, fs1599_scene_music_34,
				ARRAY_SIZE(fs1599_scene_music_34));
}

static int fs1599_power_on(struct fs1599_priv *priv)
{
	int ret;

	ret = fs1599_apply_scene(priv);
	if (ret)
		return ret;

	ret = regmap_write(priv->regmap, FS1599_REG_ACCKEY, FS1599_ACCKEY_UNLOCK);
	if (ret)
		return ret;
	ret = regmap_write(priv->regmap, FS1599_REG_OTP_PGM, 0x0010);
	if (ret)
		return ret;
	ret = regmap_write(priv->regmap, FS1599_REG_SYSCTRL, 0x0000);
	if (ret)
		return ret;
	ret = regmap_write(priv->regmap, FS1599_REG_DACCTRL, 0x00c0);
	if (ret)
		return ret;
	usleep_range(10000, 11000);
	ret = regmap_write(priv->regmap, FS1599_REG_OTP_PGM, 0x0000);
	if (ret)
		return ret;
	ret = regmap_write(priv->regmap, FS1599_REG_ACCKEY, 0x0000);
	if (!ret)
		priv->enabled = true;
	return ret;
}

static int fs1599_power_off(struct fs1599_priv *priv)
{
	int ret;

	ret = regmap_write(priv->regmap, FS1599_REG_DACCTRL, 0x0000);
	if (ret)
		return ret;
	usleep_range(20000, 21000);
	ret = regmap_write(priv->regmap, FS1599_REG_SYSCTRL, 0x0001);
	if (!ret)
		priv->enabled = false;
	return ret;
}

static int fs1599_drv_event(struct snd_soc_dapm_widget *w,
			    struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_component *comp = snd_soc_dapm_to_component(w->dapm);
	struct fs1599_priv *priv = snd_soc_component_get_drvdata(comp);
	int ret = 0;

	mutex_lock(&priv->lock);
	switch (event) {
	case SND_SOC_DAPM_POST_PMU:
		ret = fs1599_power_on(priv);
		break;
	case SND_SOC_DAPM_PRE_PMD:
		ret = fs1599_power_off(priv);
		break;
	default:
		break;
	}
	mutex_unlock(&priv->lock);
	return ret;
}

static const struct snd_soc_dapm_widget fs1599_dapm_widgets[] = {
	SND_SOC_DAPM_INPUT("IN"),
	SND_SOC_DAPM_PGA_E("SPK PA", SND_SOC_NOPM, 0, 0, NULL, 0,
			   fs1599_drv_event,
			   SND_SOC_DAPM_POST_PMU | SND_SOC_DAPM_PRE_PMD),
	SND_SOC_DAPM_OUTPUT("OUT"),
};

static const struct snd_soc_dapm_route fs1599_dapm_routes[] = {
	{ "SPK PA", NULL, "IN" },
	{ "OUT", NULL, "SPK PA" },
};

static const struct snd_soc_component_driver fs1599_component = {
	.name = "fs1599",
	.dapm_widgets = fs1599_dapm_widgets,
	.num_dapm_widgets = ARRAY_SIZE(fs1599_dapm_widgets),
	.dapm_routes = fs1599_dapm_routes,
	.num_dapm_routes = ARRAY_SIZE(fs1599_dapm_routes),
};

static ssize_t pa_enable_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct fs1599_priv *priv = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", priv->enabled);
}

static ssize_t pa_enable_store(struct device *dev,
			       struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct fs1599_priv *priv = dev_get_drvdata(dev);
	bool en;
	int ret;

	ret = kstrtobool(buf, &en);
	if (ret)
		return ret;

	mutex_lock(&priv->lock);
	ret = en ? fs1599_power_on(priv) : fs1599_power_off(priv);
	mutex_unlock(&priv->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(pa_enable);

static ssize_t registers_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct fs1599_priv *priv = dev_get_drvdata(dev);
	static const u8 regs[] = {
		0x0e, 0x10, 0x11, 0x18, 0x19, 0x21, 0x22, 0x23, 0x28,
		0x3e, 0x3f, 0x58, 0x59, 0x5a, 0x5b, 0xbc, 0xd7,
	};
	unsigned int val;
	int i, len = 0;

	for (i = 0; i < ARRAY_SIZE(regs); i++) {
		val = 0;
		if (regmap_read(priv->regmap, regs[i], &val))
			return -EIO;
		len += sysfs_emit_at(buf, len, "0x%02x: 0x%04x\n",
				     regs[i], val & 0xffff);
	}
	return len;
}
static DEVICE_ATTR_RO(registers);

static struct attribute *fs1599_attrs[] = {
	&dev_attr_pa_enable.attr,
	&dev_attr_registers.attr,
	NULL,
};
ATTRIBUTE_GROUPS(fs1599);

static int fs1599_probe(struct i2c_client *i2c)
{
	struct fs1599_priv *priv;
	unsigned int devid = 0;
	int ret;

	priv = devm_kzalloc(&i2c->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = &i2c->dev;
	priv->addr = i2c->addr;
	mutex_init(&priv->lock);
	i2c_set_clientdata(i2c, priv);

	priv->regmap = devm_regmap_init_i2c(i2c, &fs1599_regmap_cfg);
	if (IS_ERR(priv->regmap))
		return PTR_ERR(priv->regmap);

	ret = regmap_write(priv->regmap, FS1599_REG_SYSCTRL, 0x0002);
	if (ret)
		return -ENODEV;

	usleep_range(15000, 16000);

	ret = regmap_write(priv->regmap, FS1599_REG_SYSCTRL, 0x0001);
	if (ret)
		return ret;

	ret = regmap_read(priv->regmap, FS1599_REG_DEVID, &devid);
	if (ret || (devid != FS1599_DEVID_VAL && devid != 0x0300))
		return -ENODEV;

	ret = fs1599_write_seq(priv, fs1599_common_init,
			       ARRAY_SIZE(fs1599_common_init));
	if (ret)
		dev_warn(&i2c->dev, "common init returned %d\n", ret);

	ret = fs1599_apply_scene(priv);
	if (ret)
		dev_warn(&i2c->dev, "music scene init returned %d\n", ret);

	dev_info(&i2c->dev, "FS1599 speaker PA ready at 0x%02x (DEVID=0x%04x, full fsm Music)\n",
		 i2c->addr, devid);

	return devm_snd_soc_register_component(&i2c->dev, &fs1599_component,
					       NULL, 0);
}

static const struct of_device_id fs1599_of_match[] = {
	{ .compatible = "foursemi,fs1599" },
	{ .compatible = "foursemi,fs15xx" },
	{ }
};
MODULE_DEVICE_TABLE(of, fs1599_of_match);

static const struct i2c_device_id fs1599_i2c_id[] = {
	{ "fs1599" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, fs1599_i2c_id);

static struct i2c_driver fs1599_driver = {
	.driver = {
		.name = "fs1599",
		.of_match_table = fs1599_of_match,
		.dev_groups = fs1599_groups,
	},
	.probe = fs1599_probe,
	.id_table = fs1599_i2c_id,
};
module_i2c_driver(fs1599_driver);

MODULE_DESCRIPTION("Foursemi FS1599 speaker PA driver");
MODULE_LICENSE("GPL");
