// SPDX-License-Identifier: GPL-2.0-only
// Minimal AW36515 / OCP8137 / LM3644-compatible torch LED driver for TECNO KL4 (i2c5@0x63)
#include <linux/i2c.h>
#include <linux/leds.h>
#include <linux/module.h>
#include <linux/mutex.h>

#define AW36515_REG_CHIPID	0x00
#define AW36515_REG_ENABLE	0x01
#define AW36515_REG_LED1_TORCH	0x05
#define AW36515_REG_LED2_TORCH	0x06
#define AW36515_REG_FLAGS1	0x0a
#define AW36515_REG_FLAGS2	0x0b

#define AW36515_MODE_STANDBY	0x00
#define AW36515_MODE_TORCH	0x08
#define AW36515_LED1_EN		BIT(0)
#define AW36515_LED2_EN		BIT(1)
#define AW36515_MAX_TORCH	127

static int led_mask = AW36515_LED1_EN;
module_param(led_mask, int, 0644);
MODULE_PARM_DESC(led_mask, "Channel mask: 1=LED1, 2=LED2, 3=both (default 1)");

static struct i2c_client *kl4_client;
static bool created_client;

struct aw36515_priv {
	struct i2c_client *client;
	struct led_classdev cdev;
	struct mutex lock;
};

static int aw36515_set_brightness(struct led_classdev *cdev,
				  enum led_brightness brightness)
{
	struct aw36515_priv *priv = container_of(cdev, struct aw36515_priv, cdev);
	int ret = 0;

	mutex_lock(&priv->lock);
	if (brightness == LED_OFF) {
		ret = i2c_smbus_write_byte_data(priv->client, AW36515_REG_ENABLE,
						AW36515_MODE_STANDBY);
	} else {
		u8 val = min_t(unsigned int, brightness, AW36515_MAX_TORCH);
		u8 mask = led_mask & (AW36515_LED1_EN | AW36515_LED2_EN);

		if (!mask)
			mask = AW36515_LED1_EN;
		if (mask & AW36515_LED1_EN)
			ret = i2c_smbus_write_byte_data(priv->client,
							AW36515_REG_LED1_TORCH, val);
		if (!ret && (mask & AW36515_LED2_EN))
			ret = i2c_smbus_write_byte_data(priv->client,
							AW36515_REG_LED2_TORCH, val);
		if (!ret)
			ret = i2c_smbus_write_byte_data(priv->client,
							AW36515_REG_ENABLE,
							AW36515_MODE_TORCH | mask);
	}
	mutex_unlock(&priv->lock);
	return ret;
}

static int aw36515_probe(struct i2c_client *client)
{
	struct aw36515_priv *priv;
	int chipid, ret;

	chipid = i2c_smbus_read_byte_data(client, AW36515_REG_CHIPID);
	if (chipid < 0)
		return chipid;

	priv = devm_kzalloc(&client->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->client = client;
	mutex_init(&priv->lock);
	i2c_set_clientdata(client, priv);

	/* Ensure LED is off on probe */
	i2c_smbus_write_byte_data(client, AW36515_REG_ENABLE, AW36515_MODE_STANDBY);

	priv->cdev.name = "kl4:torch";
	priv->cdev.max_brightness = AW36515_MAX_TORCH;
	priv->cdev.brightness_set_blocking = aw36515_set_brightness;

	ret = devm_led_classdev_register(&client->dev, &priv->cdev);
	if (ret)
		return ret;

	dev_info(&client->dev, "AW36515/OCP8137 torch ready (chipid=0x%02x, mask=%d)\n",
		 chipid, led_mask);
	return 0;
}

static void aw36515_remove(struct i2c_client *client)
{
	i2c_smbus_write_byte_data(client, AW36515_REG_ENABLE, AW36515_MODE_STANDBY);
}

static const struct i2c_device_id aw36515_id[] = {
	{ "aw36515" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, aw36515_id);

static const struct of_device_id aw36515_of_match[] = {
	{ .compatible = "awinic,aw36515" },
	{ .compatible = "sprd,flash-aw36515" },
	{ }
};
MODULE_DEVICE_TABLE(of, aw36515_of_match);

static struct i2c_driver aw36515_driver = {
	.driver = {
		.name = "leds-aw36515",
		.of_match_table = aw36515_of_match,
	},
	.probe = aw36515_probe,
	.remove = aw36515_remove,
	.id_table = aw36515_id,
};

static int __init aw36515_init(void)
{
	int ret;
	struct i2c_adapter *adap;
	struct i2c_board_info info = {
		I2C_BOARD_INFO("aw36515", 0x63),
	};

	ret = i2c_add_driver(&aw36515_driver);
	if (ret)
		return ret;

	/* Auto-instantiate on i2c5@0x63 if not yet declared in DT */
	adap = i2c_get_adapter(5);
	if (adap) {
		kl4_client = i2c_new_client_device(adap, &info);
		if (IS_ERR(kl4_client)) {
			kl4_client = NULL;
		} else {
			created_client = true;
		}
		i2c_put_adapter(adap);
	}
	return 0;
}

static void __exit aw36515_exit(void)
{
	if (created_client && kl4_client)
		i2c_unregister_device(kl4_client);
	i2c_del_driver(&aw36515_driver);
}

module_init(aw36515_init);
module_exit(aw36515_exit);

MODULE_DESCRIPTION("AW36515/OCP8137 Torch LED driver for TECNO KL4");
MODULE_LICENSE("GPL");
