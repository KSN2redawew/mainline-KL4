// SPDX-License-Identifier: GPL-2.0
/*
 * Samsung S5K3L6 13MP RAW camera sensor driver for TECNO Spark Go 1 (KL4)
 * Register sequences extracted from stock KL4 odm/lib/libsensor_s5k3l6.so
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/units.h>
#include <media/v4l2-cci.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>

#define S5K3L6_REG_CHIP_ID		CCI_REG16(0x0000)
#define S5K3L6_CHIP_ID			0x30c6

#define S5K3L6_REG_STREAM_CTRL		CCI_REG16(0x0100)
#define S5K3L6_REG_ORIENTATION		CCI_REG8(0x0101)
#define S5K3L6_REG_EXPOSURE		CCI_REG16(0x0202)
#define S5K3L6_REG_ANALOGUE_GAIN	CCI_REG16(0x0204)
#define S5K3L6_REG_DIGITAL_GAIN		CCI_REG16(0x020e)
#define S5K3L6_REG_VTS			CCI_REG16(0x0340)
#define S5K3L6_REG_TEST_PATTERN		CCI_REG16(0x0600)
#define S5K3L6_REG_STREAM_MAGIC		CCI_REG16(0x3c1e)

#define S5K3L6_MCLK_FREQ		(24 * HZ_PER_MHZ)
#define S5K3L6_DATA_LANES		4

#define S5K3L6_PIXEL_RATE		(480 * HZ_PER_MHZ)
#define S5K3L6_EXPOSURE_MIN		4
#define S5K3L6_EXPOSURE_DEFAULT		1600
#define S5K3L6_AGAIN_MIN		32
#define S5K3L6_AGAIN_MAX		512
#define S5K3L6_AGAIN_DEFAULT		128
#define S5K3L6_DGAIN_MIN		256
#define S5K3L6_DGAIN_MAX		4095
#define S5K3L6_DGAIN_DEFAULT		256

static const char * const s5k3l6_supply_names[] = {
	"vdda",
	"vddd",
	"vddio",
};

static const s64 s5k3l6_link_freq_menu[] = {
	600000000ULL,
	284000000ULL,
	153000000ULL,
};

struct s5k3l6_mode {
	u32 width;
	u32 height;
	u32 hts;
	u32 vts;
	u32 link_freq_idx;
	const struct cci_reg_sequence *regs;
	unsigned int num_regs;
};

static const struct cci_reg_sequence s5k3l6_init_regs[] = {
	{ CCI_REG16(0x0100), 0x0000 },
	{ CCI_REG16(0x3084), 0x1314 },
	{ CCI_REG16(0x3266), 0x0001 },
	{ CCI_REG16(0x3242), 0x2020 },
	{ CCI_REG16(0x306a), 0x2f4c },
	{ CCI_REG16(0x306c), 0xca01 },
	{ CCI_REG16(0x307a), 0x0d20 },
	{ CCI_REG16(0x309e), 0x002d },
	{ CCI_REG16(0x3072), 0x0013 },
	{ CCI_REG16(0x3074), 0x0977 },
	{ CCI_REG16(0x3076), 0x9411 },
	{ CCI_REG16(0x3024), 0x0016 },
	{ CCI_REG16(0x3070), 0x3d00 },
	{ CCI_REG16(0x3002), 0x0e00 },
	{ CCI_REG16(0x3006), 0x1000 },
	{ CCI_REG16(0x300a), 0x0c00 },
	{ CCI_REG16(0x3010), 0x0400 },
	{ CCI_REG16(0x3018), 0xc500 },
	{ CCI_REG16(0x303a), 0x0204 },
	{ CCI_REG16(0x3452), 0x0001 },
	{ CCI_REG16(0x3454), 0x0001 },
	{ CCI_REG16(0x3456), 0x0001 },
	{ CCI_REG16(0x3458), 0x0001 },
	{ CCI_REG16(0x345a), 0x0002 },
	{ CCI_REG16(0x345c), 0x0014 },
	{ CCI_REG16(0x345e), 0x0002 },
	{ CCI_REG16(0x3460), 0x0014 },
	{ CCI_REG16(0x3464), 0x0006 },
	{ CCI_REG16(0x3466), 0x0012 },
	{ CCI_REG16(0x3468), 0x0012 },
	{ CCI_REG16(0x346a), 0x0012 },
	{ CCI_REG16(0x346c), 0x0012 },
	{ CCI_REG16(0x346e), 0x0012 },
	{ CCI_REG16(0x3470), 0x0012 },
	{ CCI_REG16(0x3472), 0x0008 },
	{ CCI_REG16(0x3474), 0x0004 },
	{ CCI_REG16(0x3476), 0x0044 },
	{ CCI_REG16(0x3478), 0x0004 },
	{ CCI_REG16(0x347a), 0x0044 },
	{ CCI_REG16(0x347e), 0x0006 },
	{ CCI_REG16(0x3480), 0x0010 },
	{ CCI_REG16(0x3482), 0x0010 },
	{ CCI_REG16(0x3484), 0x0010 },
	{ CCI_REG16(0x3486), 0x0010 },
	{ CCI_REG16(0x3488), 0x0010 },
	{ CCI_REG16(0x348a), 0x0010 },
	{ CCI_REG16(0x348e), 0x000c },
	{ CCI_REG16(0x3490), 0x004c },
	{ CCI_REG16(0x3492), 0x000c },
	{ CCI_REG16(0x3494), 0x004c },
	{ CCI_REG16(0x3496), 0x0020 },
	{ CCI_REG16(0x3498), 0x0006 },
	{ CCI_REG16(0x349a), 0x0008 },
	{ CCI_REG16(0x349c), 0x0008 },
	{ CCI_REG16(0x349e), 0x0008 },
	{ CCI_REG16(0x34a0), 0x0008 },
	{ CCI_REG16(0x34a2), 0x0008 },
	{ CCI_REG16(0x34a4), 0x0008 },
	{ CCI_REG16(0x34a8), 0x001a },
	{ CCI_REG16(0x34aa), 0x002a },
	{ CCI_REG16(0x34ac), 0x001a },
	{ CCI_REG16(0x34ae), 0x002a },
	{ CCI_REG16(0x34b0), 0x0080 },
	{ CCI_REG16(0x34b2), 0x0006 },
	{ CCI_REG16(0x32a2), 0x0000 },
	{ CCI_REG16(0x32a4), 0x0000 },
	{ CCI_REG16(0x32a6), 0x0000 },
	{ CCI_REG16(0x32a8), 0x0000 },
};

static const struct cci_reg_sequence s5k3l6_1052x780_regs[] = {
	{ CCI_REG16(0x0344), 0x0008 },
	{ CCI_REG16(0x0346), 0x0008 },
	{ CCI_REG16(0x0348), 0x1077 },
	{ CCI_REG16(0x034a), 0x0c37 },
	{ CCI_REG16(0x034c), 0x041c },
	{ CCI_REG16(0x034e), 0x030c },
	{ CCI_REG16(0x0900), 0x0144 },
	{ CCI_REG16(0x0380), 0x0001 },
	{ CCI_REG16(0x0382), 0x0001 },
	{ CCI_REG16(0x0384), 0x0001 },
	{ CCI_REG16(0x0386), 0x0007 },
	{ CCI_REG16(0x0114), 0x0330 },
	{ CCI_REG16(0x0110), 0x0002 },
	{ CCI_REG16(0x0136), 0x1800 },
	{ CCI_REG16(0x0304), 0x0004 },
	{ CCI_REG16(0x0306), 0x0078 },
	{ CCI_REG16(0x3c1e), 0x0000 },
	{ CCI_REG16(0x030c), 0x0003 },
	{ CCI_REG16(0x030e), 0x004d },
	{ CCI_REG16(0x3c16), 0x0002 },
	{ CCI_REG16(0x0300), 0x0006 },
	{ CCI_REG16(0x0342), 0x1270 },
	{ CCI_REG16(0x0340), 0x0350 },
	{ CCI_REG16(0x38c4), 0x0002 },
	{ CCI_REG16(0x38d8), 0x0006 },
	{ CCI_REG16(0x38da), 0x0003 },
	{ CCI_REG16(0x38dc), 0x0003 },
	{ CCI_REG16(0x38c2), 0x0003 },
	{ CCI_REG16(0x38c0), 0x0000 },
	{ CCI_REG16(0x38d6), 0x0002 },
	{ CCI_REG16(0x38d4), 0x0002 },
	{ CCI_REG16(0x38b0), 0x0002 },
	{ CCI_REG16(0x3932), 0x1800 },
	{ CCI_REG16(0x3938), 0x000c },
	{ CCI_REG16(0x0820), 0x0132 },
	{ CCI_REG16(0x380c), 0x0045 },
	{ CCI_REG16(0x3064), 0xffcf },
	{ CCI_REG16(0x309c), 0x0640 },
	{ CCI_REG16(0x3090), 0x8000 },
	{ CCI_REG16(0x3238), 0x000a },
	{ CCI_REG16(0x314a), 0x5f00 },
	{ CCI_REG16(0x3300), 0x0000 },
	{ CCI_REG16(0x3400), 0x0000 },
	{ CCI_REG16(0x3402), 0x4e46 },
	{ CCI_REG16(0x32b2), 0x000a },
	{ CCI_REG16(0x32b4), 0x000a },
	{ CCI_REG16(0x32b6), 0x000a },
	{ CCI_REG16(0x32b8), 0x000a },
	{ CCI_REG16(0x3c34), 0x0048 },
	{ CCI_REG16(0x3c36), 0x3000 },
	{ CCI_REG16(0x3c38), 0x0020 },
	{ CCI_REG16(0x393e), 0x4000 },
	{ CCI_REG16(0x303a), 0x0202 },
	{ CCI_REG16(0x3034), 0x4b00 },
	{ CCI_REG16(0x3036), 0xf729 },
	{ CCI_REG16(0x3032), 0x3500 },
	{ CCI_REG16(0x320e), 0x0480 },
};

static const struct cci_reg_sequence s5k3l6_2104x1560_regs[] = {
	{ CCI_REG16(0x0344), 0x0008 },
	{ CCI_REG16(0x0346), 0x0008 },
	{ CCI_REG16(0x0348), 0x1077 },
	{ CCI_REG16(0x034a), 0x0c37 },
	{ CCI_REG16(0x034c), 0x0838 },
	{ CCI_REG16(0x034e), 0x0618 },
	{ CCI_REG16(0x0900), 0x0122 },
	{ CCI_REG16(0x0380), 0x0001 },
	{ CCI_REG16(0x0382), 0x0001 },
	{ CCI_REG16(0x0384), 0x0001 },
	{ CCI_REG16(0x0386), 0x0003 },
	{ CCI_REG16(0x0114), 0x0330 },
	{ CCI_REG16(0x0110), 0x0002 },
	{ CCI_REG16(0x0136), 0x1800 },
	{ CCI_REG16(0x0304), 0x0004 },
	{ CCI_REG16(0x0306), 0x0078 },
	{ CCI_REG16(0x3c1e), 0x0000 },
	{ CCI_REG16(0x030c), 0x0003 },
	{ CCI_REG16(0x030e), 0x0047 },
	{ CCI_REG16(0x3c16), 0x0001 },
	{ CCI_REG16(0x0300), 0x0006 },
	{ CCI_REG16(0x0342), 0x1320 },
	{ CCI_REG16(0x0340), 0x0cbc },
	{ CCI_REG16(0x38c4), 0x0004 },
	{ CCI_REG16(0x38d8), 0x0011 },
	{ CCI_REG16(0x38da), 0x0005 },
	{ CCI_REG16(0x38dc), 0x0005 },
	{ CCI_REG16(0x38c2), 0x0005 },
	{ CCI_REG16(0x38c0), 0x0004 },
	{ CCI_REG16(0x38d6), 0x0004 },
	{ CCI_REG16(0x38d4), 0x0004 },
	{ CCI_REG16(0x38b0), 0x0007 },
	{ CCI_REG16(0x3932), 0x1000 },
	{ CCI_REG16(0x3938), 0x000c },
	{ CCI_REG16(0x0820), 0x0238 },
	{ CCI_REG16(0x380c), 0x0049 },
	{ CCI_REG16(0x3064), 0xebcf },
	{ CCI_REG16(0x309c), 0x0600 },
	{ CCI_REG16(0x3090), 0x8000 },
	{ CCI_REG16(0x3238), 0x000b },
	{ CCI_REG16(0x314a), 0x5f02 },
	{ CCI_REG16(0x3300), 0x0000 },
	{ CCI_REG16(0x3400), 0x0000 },
	{ CCI_REG16(0x3402), 0x4e46 },
	{ CCI_REG16(0x32b2), 0x0008 },
	{ CCI_REG16(0x32b4), 0x0008 },
	{ CCI_REG16(0x32b6), 0x0008 },
	{ CCI_REG16(0x32b8), 0x0008 },
	{ CCI_REG16(0x3c34), 0x0048 },
	{ CCI_REG16(0x3c36), 0x3000 },
	{ CCI_REG16(0x3c38), 0x0020 },
	{ CCI_REG16(0x393e), 0x4000 },
	{ CCI_REG16(0x303a), 0x0204 },
	{ CCI_REG16(0x3034), 0x4b01 },
	{ CCI_REG16(0x3036), 0x0029 },
	{ CCI_REG16(0x3032), 0x4800 },
	{ CCI_REG16(0x320e), 0x049e },
};

static const struct cci_reg_sequence s5k3l6_4208x3120_regs[] = {
	{ CCI_REG16(0x0344), 0x0008 },
	{ CCI_REG16(0x0346), 0x0008 },
	{ CCI_REG16(0x0348), 0x1077 },
	{ CCI_REG16(0x034a), 0x0c37 },
	{ CCI_REG16(0x034c), 0x1070 },
	{ CCI_REG16(0x034e), 0x0c30 },
	{ CCI_REG16(0x0900), 0x0000 },
	{ CCI_REG16(0x0380), 0x0001 },
	{ CCI_REG16(0x0382), 0x0001 },
	{ CCI_REG16(0x0384), 0x0001 },
	{ CCI_REG16(0x0386), 0x0001 },
	{ CCI_REG16(0x0114), 0x0330 },
	{ CCI_REG16(0x0110), 0x0002 },
	{ CCI_REG16(0x0136), 0x1800 },
	{ CCI_REG16(0x0304), 0x0004 },
	{ CCI_REG16(0x0306), 0x0078 },
	{ CCI_REG16(0x3c1e), 0x0000 },
	{ CCI_REG16(0x030c), 0x0003 },
	{ CCI_REG16(0x030e), 0x004b },
	{ CCI_REG16(0x3c16), 0x0000 },
	{ CCI_REG16(0x0300), 0x0006 },
	{ CCI_REG16(0x0342), 0x1320 },
	{ CCI_REG16(0x0340), 0x0cbc },
	{ CCI_REG16(0x38c4), 0x0009 },
	{ CCI_REG16(0x38d8), 0x002a },
	{ CCI_REG16(0x38da), 0x000a },
	{ CCI_REG16(0x38dc), 0x000b },
	{ CCI_REG16(0x38c2), 0x000a },
	{ CCI_REG16(0x38c0), 0x000f },
	{ CCI_REG16(0x38d6), 0x000a },
	{ CCI_REG16(0x38d4), 0x0009 },
	{ CCI_REG16(0x38b0), 0x000f },
	{ CCI_REG16(0x3932), 0x1800 },
	{ CCI_REG16(0x3938), 0x000c },
	{ CCI_REG16(0x0820), 0x04b0 },
	{ CCI_REG16(0x380c), 0x0090 },
	{ CCI_REG16(0x3064), 0xefcf },
	{ CCI_REG16(0x309c), 0x0640 },
	{ CCI_REG16(0x3090), 0x8800 },
	{ CCI_REG16(0x3238), 0x000c },
	{ CCI_REG16(0x314a), 0x5f00 },
	{ CCI_REG16(0x3300), 0x0000 },
	{ CCI_REG16(0x3400), 0x0000 },
	{ CCI_REG16(0x3402), 0x4e42 },
	{ CCI_REG16(0x32b2), 0x0006 },
	{ CCI_REG16(0x32b4), 0x0006 },
	{ CCI_REG16(0x32b6), 0x0006 },
	{ CCI_REG16(0x32b8), 0x0006 },
	{ CCI_REG16(0x3c34), 0x0048 },
	{ CCI_REG16(0x3c36), 0x3000 },
	{ CCI_REG16(0x3c38), 0x0020 },
	{ CCI_REG16(0x393e), 0x4000 },
	{ CCI_REG16(0x303a), 0x0204 },
	{ CCI_REG16(0x3034), 0x4b01 },
	{ CCI_REG16(0x3036), 0x0029 },
	{ CCI_REG16(0x3032), 0x4800 },
	{ CCI_REG16(0x320e), 0x049e },
};


static const struct s5k3l6_mode s5k3l6_modes[] = {
	{
		.width = 2104,
		.height = 1560,
		.hts = 0x1320,
		.vts = 0x0cbc,
		.link_freq_idx = 1,
		.regs = s5k3l6_2104x1560_regs,
		.num_regs = ARRAY_SIZE(s5k3l6_2104x1560_regs),
	},
	{
		.width = 4208,
		.height = 3120,
		.hts = 0x1320,
		.vts = 0x0cbc,
		.link_freq_idx = 0,
		.regs = s5k3l6_4208x3120_regs,
		.num_regs = ARRAY_SIZE(s5k3l6_4208x3120_regs),
	},
	{
		.width = 1052,
		.height = 780,
		.hts = 0x1270,
		.vts = 0x0350,
		.link_freq_idx = 2,
		.regs = s5k3l6_1052x780_regs,
		.num_regs = ARRAY_SIZE(s5k3l6_1052x780_regs),
	},
};

struct s5k3l6 {
	struct device *dev;
	struct regmap *regmap;
	struct clk *xclk;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *pwdn_gpio;
	struct regulator_bulk_data supplies[ARRAY_SIZE(s5k3l6_supply_names)];

	struct v4l2_subdev sd;
	struct media_pad pad;

	struct v4l2_ctrl_handler ctrls;
	struct v4l2_ctrl *link_freq;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *exposure;
	struct v4l2_ctrl *hflip;
	struct v4l2_ctrl *vflip;

	const struct s5k3l6_mode *cur_mode;
};

static inline struct s5k3l6 *to_s5k3l6(struct v4l2_subdev *sd)
{
	return container_of(sd, struct s5k3l6, sd);
}

static int s5k3l6_power_on(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct s5k3l6 *s5k3l6 = to_s5k3l6(sd);
	int ret;

	if (s5k3l6->reset_gpio)
		gpiod_set_value_cansleep(s5k3l6->reset_gpio, 1);
	if (s5k3l6->pwdn_gpio)
		gpiod_set_value_cansleep(s5k3l6->pwdn_gpio, 1);

	ret = regulator_bulk_enable(ARRAY_SIZE(s5k3l6_supply_names),
				    s5k3l6->supplies);
	if (ret) {
		dev_err(dev, "failed to enable regulators: %d\n", ret);
		return ret;
	}

	ret = clk_prepare_enable(s5k3l6->xclk);
	if (ret) {
		dev_err(dev, "failed to enable xclk: %d\n", ret);
		goto err_reg;
	}

	usleep_range(1000, 2000);
	if (s5k3l6->pwdn_gpio)
		gpiod_set_value_cansleep(s5k3l6->pwdn_gpio, 0);
	usleep_range(1000, 2000);
	if (s5k3l6->reset_gpio)
		gpiod_set_value_cansleep(s5k3l6->reset_gpio, 0);
	msleep(5);

	return 0;

err_reg:
	regulator_bulk_disable(ARRAY_SIZE(s5k3l6_supply_names),
			       s5k3l6->supplies);
	return ret;
}

static int s5k3l6_power_off(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct s5k3l6 *s5k3l6 = to_s5k3l6(sd);

	if (s5k3l6->reset_gpio)
		gpiod_set_value_cansleep(s5k3l6->reset_gpio, 1);
	if (s5k3l6->pwdn_gpio)
		gpiod_set_value_cansleep(s5k3l6->pwdn_gpio, 1);
	clk_disable_unprepare(s5k3l6->xclk);
	regulator_bulk_disable(ARRAY_SIZE(s5k3l6_supply_names),
			       s5k3l6->supplies);
	return 0;
}

static int s5k3l6_identify(struct s5k3l6 *s5k3l6)
{
	u64 val = 0;
	int ret;

	ret = cci_read(s5k3l6->regmap, S5K3L6_REG_CHIP_ID, &val, NULL);
	if (ret) {
		dev_err(s5k3l6->dev, "failed to read chip id: %d\n", ret);
		return ret;
	}
	if (val != S5K3L6_CHIP_ID) {
		dev_err(s5k3l6->dev, "unexpected chip id: 0x%04llx\n", val);
		return -ENODEV;
	}
	dev_info(s5k3l6->dev, "detected Samsung S5K3L6 (id=0x%04llx)\n", val);
	return 0;
}

static int s5k3l6_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct s5k3l6 *s5k3l6 = container_of(ctrl->handler, struct s5k3l6, ctrls);
	int ret = 0;

	if (ctrl->id == V4L2_CID_VBLANK) {
		s64 max_exp = s5k3l6->cur_mode->height + ctrl->val - 4;

		__v4l2_ctrl_modify_range(s5k3l6->exposure, S5K3L6_EXPOSURE_MIN,
					 max_exp, 1, min_t(s64, s5k3l6->exposure->val, max_exp));
	}

	ret = pm_runtime_get_if_in_use(s5k3l6->dev);
	if (!ret || ret == -EAGAIN)
		return 0;
	if (ret < 0)
		return ret;
	ret = 0;

	switch (ctrl->id) {
	case V4L2_CID_ANALOGUE_GAIN:
		cci_write(s5k3l6->regmap, S5K3L6_REG_ANALOGUE_GAIN, ctrl->val, &ret);
		break;
	case V4L2_CID_DIGITAL_GAIN:
		cci_write(s5k3l6->regmap, S5K3L6_REG_DIGITAL_GAIN, ctrl->val, &ret);
		break;
	case V4L2_CID_EXPOSURE:
		cci_write(s5k3l6->regmap, S5K3L6_REG_EXPOSURE, ctrl->val, &ret);
		break;
	case V4L2_CID_VBLANK:
		cci_write(s5k3l6->regmap, S5K3L6_REG_VTS,
			  s5k3l6->cur_mode->height + ctrl->val, &ret);
		break;
	case V4L2_CID_HFLIP:
	case V4L2_CID_VFLIP:
		cci_write(s5k3l6->regmap, S5K3L6_REG_ORIENTATION,
			  (s5k3l6->hflip->val ? BIT(0) : 0) |
			  (s5k3l6->vflip->val ? BIT(1) : 0), &ret);
		break;
	case V4L2_CID_TEST_PATTERN:
		cci_write(s5k3l6->regmap, S5K3L6_REG_TEST_PATTERN, ctrl->val, &ret);
		break;
	default:
		ret = -EINVAL;
		break;
	}

	pm_runtime_put(s5k3l6->dev);
	return ret;
}

static const struct v4l2_ctrl_ops s5k3l6_ctrl_ops = {
	.s_ctrl = s5k3l6_set_ctrl,
};

static const char * const s5k3l6_test_pattern_menu[] = {
	"Disabled",
	"Solid Color",
	"Color Bars",
	"Grey Color Bars",
	"PN9",
};

static int s5k3l6_init_controls(struct s5k3l6 *s5k3l6)
{
	const struct s5k3l6_mode *mode = s5k3l6->cur_mode;
	struct v4l2_ctrl_handler *hdl = &s5k3l6->ctrls;
	u32 vblank_def = mode->vts - mode->height;
	u32 hblank_def = mode->hts - mode->width;
	int ret;

	v4l2_ctrl_handler_init(hdl, 9);

	s5k3l6->link_freq = v4l2_ctrl_new_int_menu(hdl, &s5k3l6_ctrl_ops,
						   V4L2_CID_LINK_FREQ,
						   ARRAY_SIZE(s5k3l6_link_freq_menu) - 1,
						   mode->link_freq_idx,
						   s5k3l6_link_freq_menu);
	if (s5k3l6->link_freq)
		s5k3l6->link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	v4l2_ctrl_new_std(hdl, &s5k3l6_ctrl_ops, V4L2_CID_PIXEL_RATE,
			  S5K3L6_PIXEL_RATE, S5K3L6_PIXEL_RATE, 1, S5K3L6_PIXEL_RATE);

	s5k3l6->hblank = v4l2_ctrl_new_std(hdl, &s5k3l6_ctrl_ops, V4L2_CID_HBLANK,
					   hblank_def, hblank_def, 1, hblank_def);
	if (s5k3l6->hblank)
		s5k3l6->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	s5k3l6->vblank = v4l2_ctrl_new_std(hdl, &s5k3l6_ctrl_ops, V4L2_CID_VBLANK,
					   vblank_def, 0xfff0 - mode->height, 1, vblank_def);

	s5k3l6->exposure = v4l2_ctrl_new_std(hdl, &s5k3l6_ctrl_ops, V4L2_CID_EXPOSURE,
					     S5K3L6_EXPOSURE_MIN, mode->vts - 4, 1,
					     min_t(u32, S5K3L6_EXPOSURE_DEFAULT, mode->vts - 4));

	v4l2_ctrl_new_std(hdl, &s5k3l6_ctrl_ops, V4L2_CID_ANALOGUE_GAIN,
			  S5K3L6_AGAIN_MIN, S5K3L6_AGAIN_MAX, 1, S5K3L6_AGAIN_DEFAULT);

	v4l2_ctrl_new_std(hdl, &s5k3l6_ctrl_ops, V4L2_CID_DIGITAL_GAIN,
			  S5K3L6_DGAIN_MIN, S5K3L6_DGAIN_MAX, 1, S5K3L6_DGAIN_DEFAULT);

	s5k3l6->hflip = v4l2_ctrl_new_std(hdl, &s5k3l6_ctrl_ops, V4L2_CID_HFLIP, 0, 1, 1, 0);
	s5k3l6->vflip = v4l2_ctrl_new_std(hdl, &s5k3l6_ctrl_ops, V4L2_CID_VFLIP, 0, 1, 1, 0);

	v4l2_ctrl_new_std_menu_items(hdl, &s5k3l6_ctrl_ops, V4L2_CID_TEST_PATTERN,
				     ARRAY_SIZE(s5k3l6_test_pattern_menu) - 1,
				     0, 0, s5k3l6_test_pattern_menu);

	if (hdl->error) {
		ret = hdl->error;
		v4l2_ctrl_handler_free(hdl);
		return ret;
	}

	s5k3l6->sd.ctrl_handler = hdl;
	return 0;
}

static int s5k3l6_enum_mbus_code(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *sd_state,
				 struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index > 0)
		return -EINVAL;
	code->code = MEDIA_BUS_FMT_SGRBG10_1X10;
	return 0;
}

static int s5k3l6_enum_frame_size(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *sd_state,
				  struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index >= ARRAY_SIZE(s5k3l6_modes))
		return -EINVAL;
	if (fse->code != MEDIA_BUS_FMT_SGRBG10_1X10)
		return -EINVAL;
	fse->min_width = s5k3l6_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = s5k3l6_modes[fse->index].height;
	fse->max_height = fse->min_height;
	return 0;
}

static int s5k3l6_set_pad_format(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *sd_state,
				 struct v4l2_subdev_format *fmt)
{
	struct s5k3l6 *s5k3l6 = to_s5k3l6(sd);
	const struct s5k3l6_mode *mode;
	struct v4l2_mbus_framefmt *framefmt;

	mode = v4l2_find_nearest_size(s5k3l6_modes, ARRAY_SIZE(s5k3l6_modes),
				      width, height,
				      fmt->format.width, fmt->format.height);

	fmt->format.code = MEDIA_BUS_FMT_SGRBG10_1X10;
	fmt->format.width = mode->width;
	fmt->format.height = mode->height;
	fmt->format.field = V4L2_FIELD_NONE;
	fmt->format.colorspace = V4L2_COLORSPACE_RAW;
	fmt->format.ycbcr_enc = V4L2_YCBCR_ENC_601;
	fmt->format.quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->format.xfer_func = V4L2_XFER_FUNC_NONE;

	framefmt = v4l2_subdev_state_get_format(sd_state, fmt->pad);
	*framefmt = fmt->format;

	if (fmt->which == V4L2_SUBDEV_FORMAT_ACTIVE) {
		s5k3l6->cur_mode = mode;
		__v4l2_ctrl_s_ctrl(s5k3l6->link_freq, mode->link_freq_idx);
		__v4l2_ctrl_modify_range(s5k3l6->hblank,
					 mode->hts - mode->width,
					 mode->hts - mode->width, 1,
					 mode->hts - mode->width);
		__v4l2_ctrl_modify_range(s5k3l6->vblank,
					 mode->vts - mode->height,
					 0xfff0 - mode->height, 1,
					 mode->vts - mode->height);
	}

	return 0;
}

static int s5k3l6_init_state(struct v4l2_subdev *sd,
			     struct v4l2_subdev_state *sd_state)
{
	struct v4l2_subdev_format fmt = {
		.which = V4L2_SUBDEV_FORMAT_TRY,
		.pad = 0,
		.format = {
			.code = MEDIA_BUS_FMT_SGRBG10_1X10,
			.width = s5k3l6_modes[0].width,
			.height = s5k3l6_modes[0].height,
			.field = V4L2_FIELD_NONE,
			.colorspace = V4L2_COLORSPACE_RAW,
		},
	};
	return s5k3l6_set_pad_format(sd, sd_state, &fmt);
}

static int s5k3l6_set_stream(struct v4l2_subdev *sd, int enable)
{
	struct s5k3l6 *s5k3l6 = to_s5k3l6(sd);
	int ret = 0;

	if (enable) {
		ret = pm_runtime_resume_and_get(s5k3l6->dev);
		if (ret < 0)
			return ret;

		ret = cci_multi_reg_write(s5k3l6->regmap, s5k3l6_init_regs,
					  ARRAY_SIZE(s5k3l6_init_regs), NULL);
		if (ret)
			goto err_pm;

		ret = cci_multi_reg_write(s5k3l6->regmap, s5k3l6->cur_mode->regs,
					  s5k3l6->cur_mode->num_regs, NULL);
		if (ret)
			goto err_pm;

		ret = __v4l2_ctrl_handler_setup(&s5k3l6->ctrls);
		if (ret)
			goto err_pm;

		cci_write(s5k3l6->regmap, S5K3L6_REG_STREAM_MAGIC, 0x0100, &ret);
		cci_write(s5k3l6->regmap, S5K3L6_REG_STREAM_CTRL, 0x0103, &ret);
		cci_write(s5k3l6->regmap, S5K3L6_REG_STREAM_MAGIC, 0x0000, &ret);
		if (ret)
			goto err_pm;
	} else {
		cci_write(s5k3l6->regmap, S5K3L6_REG_STREAM_CTRL, 0x0000, &ret);
		usleep_range(3000, 4000);
		pm_runtime_put(s5k3l6->dev);
	}

	return ret;

err_pm:
	pm_runtime_put(s5k3l6->dev);
	return ret;
}

static const struct v4l2_subdev_video_ops s5k3l6_video_ops = {
	.s_stream = s5k3l6_set_stream,
};

static const struct v4l2_subdev_pad_ops s5k3l6_pad_ops = {
	.enum_mbus_code = s5k3l6_enum_mbus_code,
	.enum_frame_size = s5k3l6_enum_frame_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = s5k3l6_set_pad_format,
};

static const struct v4l2_subdev_ops s5k3l6_subdev_ops = {
	.video = &s5k3l6_video_ops,
	.pad = &s5k3l6_pad_ops,
};

static const struct v4l2_subdev_internal_ops s5k3l6_internal_ops = {
	.init_state = s5k3l6_init_state,
};

static int s5k3l6_check_hwcfg(struct s5k3l6 *s5k3l6)
{
	struct fwnode_handle *endpoint;
	struct v4l2_fwnode_endpoint ep_cfg = {
		.bus_type = V4L2_MBUS_CSI2_DPHY,
	};
	int ret;

	endpoint = fwnode_graph_get_next_endpoint(dev_fwnode(s5k3l6->dev), NULL);
	if (!endpoint)
		return dev_err_probe(s5k3l6->dev, -EINVAL, "no endpoint node\n");

	ret = v4l2_fwnode_endpoint_alloc_parse(endpoint, &ep_cfg);
	fwnode_handle_put(endpoint);
	if (ret)
		return ret;

	if (ep_cfg.bus.mipi_csi2.num_data_lanes != S5K3L6_DATA_LANES) {
		dev_err(s5k3l6->dev, "only 4 CSI-2 data lanes supported\n");
		ret = -EINVAL;
	}

	v4l2_fwnode_endpoint_free(&ep_cfg);
	return ret;
}

static int s5k3l6_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct s5k3l6 *s5k3l6;
	unsigned int i;
	int ret;

	s5k3l6 = devm_kzalloc(dev, sizeof(*s5k3l6), GFP_KERNEL);
	if (!s5k3l6)
		return -ENOMEM;

	s5k3l6->dev = dev;
	s5k3l6->regmap = devm_cci_regmap_init_i2c(client, 16);
	if (IS_ERR(s5k3l6->regmap))
		return dev_err_probe(dev, PTR_ERR(s5k3l6->regmap),
				     "failed to init cci regmap\n");

	ret = s5k3l6_check_hwcfg(s5k3l6);
	if (ret)
		return ret;

	s5k3l6->xclk = devm_clk_get(dev, NULL);
	if (IS_ERR(s5k3l6->xclk))
		return dev_err_probe(dev, PTR_ERR(s5k3l6->xclk), "failed to get xclk\n");

	clk_set_rate(s5k3l6->xclk, S5K3L6_MCLK_FREQ);

	for (i = 0; i < ARRAY_SIZE(s5k3l6_supply_names); i++)
		s5k3l6->supplies[i].supply = s5k3l6_supply_names[i];

	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(s5k3l6_supply_names),
				      s5k3l6->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "failed to get regulators\n");

	s5k3l6->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(s5k3l6->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(s5k3l6->reset_gpio), "reset gpio error\n");

	s5k3l6->pwdn_gpio = devm_gpiod_get_optional(dev, "powerdown", GPIOD_OUT_HIGH);
	if (IS_ERR(s5k3l6->pwdn_gpio))
		return dev_err_probe(dev, PTR_ERR(s5k3l6->pwdn_gpio), "powerdown gpio error\n");

	v4l2_i2c_subdev_init(&s5k3l6->sd, client, &s5k3l6_subdev_ops);
	s5k3l6->sd.internal_ops = &s5k3l6_internal_ops;
	s5k3l6->cur_mode = &s5k3l6_modes[0];

	ret = s5k3l6_power_on(dev);
	if (ret)
		return ret;

	ret = s5k3l6_identify(s5k3l6);
	if (ret)
		goto err_power_off;

	ret = s5k3l6_init_controls(s5k3l6);
	if (ret)
		goto err_power_off;

	s5k3l6->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	s5k3l6->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	s5k3l6->pad.flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&s5k3l6->sd.entity, 1, &s5k3l6->pad);
	if (ret)
		goto err_ctrls;

	s5k3l6->sd.state_lock = s5k3l6->ctrls.lock;
	ret = v4l2_subdev_init_finalize(&s5k3l6->sd);
	if (ret)
		goto err_media;

	pm_runtime_set_active(dev);
	pm_runtime_enable(dev);
	pm_runtime_idle(dev);

	ret = v4l2_async_register_subdev_sensor(&s5k3l6->sd);
	if (ret)
		goto err_pm;

	return 0;

err_pm:
	pm_runtime_disable(dev);
	pm_runtime_set_suspended(dev);
	v4l2_subdev_cleanup(&s5k3l6->sd);
err_media:
	media_entity_cleanup(&s5k3l6->sd.entity);
err_ctrls:
	v4l2_ctrl_handler_free(&s5k3l6->ctrls);
err_power_off:
	s5k3l6_power_off(dev);
	return ret;
}

static void s5k3l6_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct s5k3l6 *s5k3l6 = to_s5k3l6(sd);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&s5k3l6->ctrls);
	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev))
		s5k3l6_power_off(&client->dev);
	pm_runtime_set_suspended(&client->dev);
}

static DEFINE_RUNTIME_DEV_PM_OPS(s5k3l6_pm_ops, s5k3l6_power_off,
				 s5k3l6_power_on, NULL);

static const struct of_device_id s5k3l6_of_match[] = {
	{ .compatible = "samsung,s5k3l6" },
	{ }
};
MODULE_DEVICE_TABLE(of, s5k3l6_of_match);

static struct i2c_driver s5k3l6_driver = {
	.driver = {
		.name = "s5k3l6",
		.of_match_table = s5k3l6_of_match,
		.pm = &s5k3l6_pm_ops,
	},
	.probe = s5k3l6_probe,
	.remove = s5k3l6_remove,
};
module_i2c_driver(s5k3l6_driver);

MODULE_DESCRIPTION("Samsung S5K3L6 13MP camera sensor driver");
MODULE_LICENSE("GPL");
