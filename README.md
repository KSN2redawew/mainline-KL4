# Mainline KL4

Mainline Linux `7.1.0-rc1` patches and drivers for the **TECNO Spark Go 1 (KL4)** (`ums9230`), running **Arch Linux ARM aarch64 + GNOME 51 (Wayland)** on slot `b`.

Based on `ums9230-mainline/linux` (`7.1.0-rc1`) + Xiaomi Redmi A5 (`serenity`) patches adapted for KL4.

## Status (Verified Live — 2026-12-25)

### Working
- [x] Boot (`boot_b` / `vendor_boot_b`, Arch Linux ARM aarch64, `49 GB` rootfs on `userdata`)
- [x] Native display (`sprd-drm` + `panel-synaptics-td4160-kl4.c`, TXD `ID416001`, `60 / 90 / 120 Hz`, exact bootloader DPU/DSI register match)
- [x] Backlight (MIPI DCS `0x51` 12-bit, `/sys/class/backlight/31100000.dsi.0`, working in GNOME Quick Settings)
- [x] GPU (`panfrost` / Mali-G57, `mesa` 26.3.3, GNOME 51 Wayland)
- [x] Touchscreen (`synaptics_tcm2` TD4160 ZeroFlash, `spi3.0`, exact 16-bit KL4 report layout, `IRQF_TRIGGER_FALLING`, native Mutter/GNOME rotation on `DSI-1`)
- [x] Wi-Fi (Marlin3 / SC2355 `sprd_wcn` + `sc23xx_wlan_sipc`, `wlan0` via NetworkManager)
- [x] Bluetooth 5.0 (`btsprdsipc`, `hci0` powered on)
- [x] USB gadget (NCM `usb0` `192.168.7.2` + CDC-ACM `ttyGS0`, `dr_mode = "peripheral"`)
- [x] Buttons (`Vol+ / Vol−` fixed, Power button)
- [x] Vibration, RTC, ZRAM (`zstd`), eMMC / microSD
- [x] Battery fuel gauge (`sc2730_fgu`, read-only status/voltage)

### Not Yet Ported / In Progress
- [ ] Charger IC (`sc76930_charger` on `i2c6@0x6a`) — not ported yet; phone discharges while running Linux
- [ ] External speaker PA (`aw87391` @ `0x58`/`0x59` or `fs1599` @ `0x34`/`0x35` on `i2c2`)
- [ ] Safe CPU frequency scaling (`sprd-cpufreq-v2` — disabled for now due to shared `DCDC_CPU` rail)
- [ ] Sensors (`sprd_shub` / IIO)
- [ ] Hardware video decoding (`VSP` H.264 stateless decoder)

## Key Files Updated
- `arch/arm64/boot/dts/sprd/ums9230-tecno-kl4.dts` — KL4 DTS with `sprd-drm`, `TD4160` panel, swapped volume keys, `usb` peripheral mode, disabled `simple-framebuffer`/`pwm-backlight`/`pmic_typec_pd`
- `arch/arm64/boot/dts/sprd/Makefile` — builds `ums9230-tecno-kl4.dtb`
- `arch/arm64/configs/kl4_defconfig` — updated kernel defconfig
- `drivers/gpu/drm/panel/panel-synaptics-td4160-kl4.c` — TXD TD4160 DSI panel driver (`60/90/120 Hz`, DCS `0x51` 12-bit backlight)
- `drivers/gpu/drm/sprd/sprd_dpu.c` — re-program `sprd_dpi_init()` after `sprd_dpu_stop()` (fixes `dpu_r5p0` shadowed `DPI_H`/`DPI_V` writes)
- `drivers/gpu/drm/sprd/sprd_dsi.c` — honor `MIPI_DSI_MODE_VIDEO_NO_HBP` / `MIPI_DSI_MODE_VIDEO_NO_HFP` and clear `LP_VBP_EN` (`VID_CFG=0x8d02`)
- `drivers/input/touchscreen/synaptics_tcm2/` — TD4160 ZeroFlash `MODE_HOSTDOWNLOAD_FIRMWARE`, `IRQF_TRIGGER_FALLING`, NULL-safe SPI buffers, exact 16-bit KL4 touch report layout

> **Note:** Temporary `KL4-DPU` / `KL4-DSI` / `KL4-DPHY` `dev_info` register dump helpers are still present in `sprd_dpu.c` and `sprd_dsi.c` (used to verify exact bootloader register match) and can be removed on the next kernel rebuild.
