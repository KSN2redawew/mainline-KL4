// SPDX-License-Identifier: GPL-2.0-only
/*
 * Synaptics TD4160 (TDDI) 720x1600 video-mode DSI panel driver for
 * TECNO Spark Go 1 (KL4) - boot-handoff mode (no reset/init/ESD).
 *
 * Timings from stock KL4 dtbo_a.img:
 *   lcd_td4160_hdp_dsi_vdo_txd_inx_kl4 (ID416001, TXD 6.67", 70x155 mm):
 *     4 lanes, RGB888, video burst, hs_rate = 1070000 kHz, lp_rate = 20000 kHz,
 *     pixel clock = 178.3 MHz (0xaa0a460), h = 720+52+4+44 = 820,
 *     v_base = 1600+4+30 = 1634:
 *       timing0 (90 Hz, native): vfp = 788 (0x314) -> vtotal = 2422 (89.78 Hz)
 *       timing2 (120 Hz):        vfp = 180 (0xb4)  -> vtotal = 1814 (119.87 Hz)
 *       60 Hz (derived):         vfp = 1990        -> vtotal = 3624 (60.00 Hz)
 *   lcd_td4160_hdp_dsi_vdo_djn_boe_kl4 (DJN 6.67", 70x155 mm):
 *     h = 720+52+4+48 = 824, v_base = 1600+4+32 = 1636:
 *       timing0 (90 Hz, native): vfp = 770 (0x302) -> vtotal = 2406 (89.95 Hz)
 *       timing2 (120 Hz):        vfp = 170 (0xaa)  -> vtotal = 1806 (119.83 Hz)
 *       60 Hz (derived):         vfp = 1970        -> vtotal = 3606 (60.01 Hz)
 *
 * Backlight: MIPI DCS 0x51, 12-bit big-endian (0..4095, default 0xa5a = 2650),
 * DCS 0x53 = 0x24 (BCTRL | BL), DCS 0x55 = 0x00.
 *
 * Display and ZeroFlash touch share the TD4160 IC, so this driver deliberately
 * leaves power/bias rails and RESX untouched and only sends Sleep-Out/Display-On
 * and Display-Off/Sleep-In (preserving touch firmware in RAM).
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/property.h>

#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>

#include <video/mipi_display.h>

#define TD4160_BL_MAX		4095
#define TD4160_BL_DEFAULT	0xa5a	/* 2650, stock KL4 default-brightness */

struct td4160_variant {
	const struct drm_display_mode *modes;
	unsigned int num_modes;
	unsigned long hs_rate;
	unsigned long lp_rate;
};

struct td4160_panel {
	struct drm_panel panel;
	const struct td4160_variant *var;
	struct mipi_dsi_device *dsi;
	struct mutex lock;
	bool prepared;
};

static inline struct td4160_panel *to_td4160_panel(struct drm_panel *panel)
{
	return container_of(panel, struct td4160_panel, panel);
}

static int td4160_on(struct td4160_panel *ctx)
{
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };

	/* stock sprd,sleep-out-command: [13 78 00 01 11] [13 14 00 01 29] */
	mipi_dsi_dcs_exit_sleep_mode_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 120);
	mipi_dsi_dcs_set_display_on_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 20);

	/* stock initial-command sets 0x53 = 0x24 (BCTRL | BL) and 0x55 = 0x00 */
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, MIPI_DCS_WRITE_CONTROL_DISPLAY, 0x24);
	mipi_dsi_dcs_write_seq_multi(&dsi_ctx, MIPI_DCS_WRITE_POWER_SAVE, 0x00);

	return dsi_ctx.accum_err;
}

static int td4160_off(struct td4160_panel *ctx)
{
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };

	/* stock sprd,sleep-in-command: [13 14 00 01 28] [13 78 00 01 10] */
	mipi_dsi_dcs_set_display_off_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 20);
	mipi_dsi_dcs_enter_sleep_mode_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 120);

	return dsi_ctx.accum_err;
}

static int td4160_prepare(struct drm_panel *panel)
{
	struct td4160_panel *ctx = to_td4160_panel(panel);
	int ret;

	mutex_lock(&ctx->lock);
	ret = td4160_on(ctx);
	if (ret < 0) {
		dev_err(&ctx->dsi->dev, "failed to turn panel on: %d\n", ret);
		mutex_unlock(&ctx->lock);
		return ret;
	}
	ctx->prepared = true;

	if (ctx->panel.backlight) {
		u16 level = backlight_get_brightness(ctx->panel.backlight);
		int bl_ret = mipi_dsi_dcs_set_display_brightness_large(ctx->dsi, level);

		if (bl_ret < 0)
			dev_warn(&ctx->dsi->dev, "failed to restore brightness %u: %d\n",
				 level, bl_ret);
	}
	mutex_unlock(&ctx->lock);

	return 0;
}

static int td4160_unprepare(struct drm_panel *panel)
{
	struct td4160_panel *ctx = to_td4160_panel(panel);
	int ret;

	mutex_lock(&ctx->lock);
	ctx->prepared = false;
	ret = td4160_off(ctx);
	if (ret < 0)
		dev_err(&ctx->dsi->dev, "failed to turn panel off: %d\n", ret);
	mutex_unlock(&ctx->lock);

	return 0;
}

static const struct drm_display_mode td4160_txd_modes[] = {
	/* 60 Hz (exact KL4 bootloader / KL4s timing0: 59.98 Hz, DPI_H=0x0c80c404 DPI_V=0x3fc01e04) */
	{
		.clock = 178300,
		.hdisplay = 720,
		.hsync_start = 720 + 200,
		.hsync_end = 720 + 200 + 4,
		.htotal = 720 + 200 + 4 + 196,
		.vdisplay = 1600,
		.vsync_start = 1600 + 1020,
		.vsync_end = 1600 + 1020 + 4,
		.vtotal = 1600 + 1020 + 4 + 30,
		.width_mm = 70,
		.height_mm = 155,
		.type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED,
	},
	/* 90 Hz (stock KL4 timing0: 89.78 Hz) */
	{
		.clock = 178300,
		.hdisplay = 720,
		.hsync_start = 720 + 52,
		.hsync_end = 720 + 52 + 4,
		.htotal = 720 + 52 + 4 + 44,
		.vdisplay = 1600,
		.vsync_start = 1600 + 788,
		.vsync_end = 1600 + 788 + 4,
		.vtotal = 1600 + 788 + 4 + 30,
		.width_mm = 70,
		.height_mm = 155,
		.type = DRM_MODE_TYPE_DRIVER,
	},
	/* 120 Hz (stock KL4 timing2: 119.87 Hz) */
	{
		.clock = 178300,
		.hdisplay = 720,
		.hsync_start = 720 + 52,
		.hsync_end = 720 + 52 + 4,
		.htotal = 720 + 52 + 4 + 44,
		.vdisplay = 1600,
		.vsync_start = 1600 + 180,
		.vsync_end = 1600 + 180 + 4,
		.vtotal = 1600 + 180 + 4 + 30,
		.width_mm = 70,
		.height_mm = 155,
		.type = DRM_MODE_TYPE_DRIVER,
	},
};

static const struct drm_display_mode td4160_djn_modes[] = {
	/* 90 Hz (stock native-mode timing0: 89.95 Hz) */
	{
		.clock = 178300,
		.hdisplay = 720,
		.hsync_start = 720 + 52,
		.hsync_end = 720 + 52 + 4,
		.htotal = 720 + 52 + 4 + 48,
		.vdisplay = 1600,
		.vsync_start = 1600 + 770,
		.vsync_end = 1600 + 770 + 4,
		.vtotal = 1600 + 770 + 4 + 32,
		.width_mm = 70,
		.height_mm = 155,
		.type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED,
	},
	/* 120 Hz (stock timing2: 119.83 Hz) */
	{
		.clock = 178300,
		.hdisplay = 720,
		.hsync_start = 720 + 52,
		.hsync_end = 720 + 52 + 4,
		.htotal = 720 + 52 + 4 + 48,
		.vdisplay = 1600,
		.vsync_start = 1600 + 170,
		.vsync_end = 1600 + 170 + 4,
		.vtotal = 1600 + 170 + 4 + 32,
		.width_mm = 70,
		.height_mm = 155,
		.type = DRM_MODE_TYPE_DRIVER,
	},
	/* 60 Hz (derived: vtotal 3606 -> 60.01 Hz) */
	{
		.clock = 178300,
		.hdisplay = 720,
		.hsync_start = 720 + 52,
		.hsync_end = 720 + 52 + 4,
		.htotal = 720 + 52 + 4 + 48,
		.vdisplay = 1600,
		.vsync_start = 1600 + 1970,
		.vsync_end = 1600 + 1970 + 4,
		.vtotal = 1600 + 1970 + 4 + 32,
		.width_mm = 70,
		.height_mm = 155,
		.type = DRM_MODE_TYPE_DRIVER,
	},
};

static const struct td4160_variant td4160_txd_var = {
	.modes = td4160_txd_modes,
	.num_modes = ARRAY_SIZE(td4160_txd_modes),
	.hs_rate = 1070000000,
	.lp_rate = 20000000,
};

static const struct td4160_variant td4160_djn_var = {
	.modes = td4160_djn_modes,
	.num_modes = ARRAY_SIZE(td4160_djn_modes),
	.hs_rate = 1070000000,
	.lp_rate = 20000000,
};

static int td4160_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct td4160_panel *ctx = to_td4160_panel(panel);
	unsigned int i, count = 0;

	for (i = 0; i < ctx->var->num_modes; i++) {
		struct drm_display_mode *mode;

		mode = drm_mode_duplicate(connector->dev, &ctx->var->modes[i]);
		if (!mode)
			continue;

		drm_mode_set_name(mode);
		mode->type |= DRM_MODE_TYPE_DRIVER | (i == 0 ? DRM_MODE_TYPE_PREFERRED : 0);
		drm_mode_probed_add(connector, mode);
		count++;
	}

	connector->display_info.width_mm = ctx->var->modes[0].width_mm;
	connector->display_info.height_mm = ctx->var->modes[0].height_mm;

	return count;
}

static const struct drm_panel_funcs td4160_panel_funcs = {
	.prepare = td4160_prepare,
	.unprepare = td4160_unprepare,
	.get_modes = td4160_get_modes,
};

static int td4160_bl_update_status(struct backlight_device *bl)
{
	struct td4160_panel *ctx = bl_get_data(bl);
	u16 level = backlight_get_brightness(bl);
	int ret;

	mutex_lock(&ctx->lock);
	ret = ctx->prepared ?
		mipi_dsi_dcs_set_display_brightness_large(ctx->dsi, level) : 0;
	mutex_unlock(&ctx->lock);

	return ret < 0 ? ret : 0;
}

static const struct backlight_ops td4160_bl_ops = {
	.options = BL_CORE_SUSPENDRESUME,
	.update_status = td4160_bl_update_status,
};

static struct backlight_device *td4160_bl_register(struct td4160_panel *ctx)
{
	struct mipi_dsi_device *dsi = ctx->dsi;
	const struct backlight_properties props = {
		.type = BACKLIGHT_RAW,
		.brightness = TD4160_BL_DEFAULT,
		.max_brightness = TD4160_BL_MAX,
	};

	return devm_backlight_device_register(&dsi->dev, dev_name(&dsi->dev), &dsi->dev,
					      ctx, &td4160_bl_ops, &props);
}

static int td4160_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct td4160_panel *ctx;
	int ret;

	ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	ctx->var = device_get_match_data(dev);
	if (!ctx->var)
		return -ENODEV;

	ctx->dsi = dsi;
	mipi_dsi_set_drvdata(dsi, ctx);

	ret = devm_mutex_init(dev, &ctx->lock);
	if (ret)
		return ret;

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	/* Stock KL4 DTBO sets sprd,hporch-lp-disable = <1> */
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST |
			  MIPI_DSI_MODE_VIDEO_HSE |
			  MIPI_DSI_MODE_VIDEO_NO_HFP |
			  MIPI_DSI_MODE_VIDEO_NO_HBP;
	dsi->hs_rate = ctx->var->hs_rate;
	dsi->lp_rate = ctx->var->lp_rate;

	drm_panel_init(&ctx->panel, dev, &td4160_panel_funcs, DRM_MODE_CONNECTOR_DSI);
	ctx->panel.prepare_prev_first = true;

	ctx->panel.backlight = td4160_bl_register(ctx);
	if (IS_ERR(ctx->panel.backlight))
		return dev_err_probe(dev, PTR_ERR(ctx->panel.backlight),
				     "failed to register backlight\n");

	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		drm_panel_remove(&ctx->panel);
		return dev_err_probe(dev, ret, "failed to attach to DSI host\n");
	}

	dev_info(dev, "TD4160 KL4 panel registered (%u modes, DCS 0x51 12-bit backlight)\n",
		 ctx->var->num_modes);
	return 0;
}

static void td4160_remove(struct mipi_dsi_device *dsi)
{
	struct td4160_panel *ctx = mipi_dsi_get_drvdata(dsi);
	int ret;

	ret = mipi_dsi_detach(dsi);
	if (ret < 0)
		dev_err(&dsi->dev, "failed to detach from DSI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id td4160_of_match[] = {
	{ .compatible = "synaptics,td4160-kl4", .data = &td4160_txd_var },
	{ .compatible = "synaptics,td4160-kl4-txd", .data = &td4160_txd_var },
	{ .compatible = "synaptics,td4160-kl4-djn", .data = &td4160_djn_var },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, td4160_of_match);

static struct mipi_dsi_driver td4160_driver = {
	.probe = td4160_probe,
	.remove = td4160_remove,
	.driver = {
		.name = "panel-synaptics-td4160-kl4",
		.of_match_table = td4160_of_match,
	},
};
module_mipi_dsi_driver(td4160_driver);

MODULE_DESCRIPTION("DRM panel driver for Synaptics TD4160 720x1600 DSI panel (TECNO Spark Go 1 KL4)");
MODULE_LICENSE("GPL");
