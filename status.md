# Main Status

- Device: TECNO Spark Go 1 (KL4)
- SoC: Unisoc Tiger T615 (UMS9230)
- CPU: Octa-core (2x Cortex-A75 + 6x Cortex-A55)
- GPU: ARM Mali-G57 MC1
- RAM: 3GB / 4GB
- Storage: 64GB / 128GB eMMC
- Display: 6.67" HD+ IPS LCD (720 x 1600), 120Hz
- Battery: 5000mAh

> [!IMPORTANT]
> This project is in early development. Arch Linux ARM + GNOME 51.2 boots and is usable over USB/Wi-Fi. Modem works at the AT level but has not been tested with a SIM card. Cameras stream raw frames, and torch/background GNSS are disabled by default.

| Feature | Notes | Status |
|---|---|---|
| Linux Boot | Kernel 7.1.0-rc1, slot `b` | ✅ |
| GNOME Desktop | Arch Linux ARM + GNOME 51.2 (Wayland) | ✅ |
| Internal Storage | eMMC (`userdata` rootfs) | ✅ |
| microSD | Dedicated slot (`mmc1`, untested with card) | ❌ |
| Display | 720 × 1600, 60 / 90 / 120Hz | ✅ |
| Touchscreen | TD4160 ZeroFlash, multi-touch | ✅ |
| GPU | ARM Mali-G57 (Panfrost) | ✅ |
| Side Buttons | Vol+ / Vol−, Power (screen toggle / poweroff) | ✅ |
| Battery | 5000mAh (`sc2730_fgu`) | ✅ |
| Charging | SC76930 (`i2c6@0x6a`) | ✅ |
| CPUFreq | Up to 1.82GHz (`sprd-cpufreq-v2`) | ✅ |
| USB | USB Type-C gadget (`usb0` NCM + `ttyGS0`) | ✅ |
| USB OTG | USB Host support | ❌ |
| Wi-Fi | Marlin3 SC2355 (2.4GHz OK, 5GHz VHT80 loss) | ⚠️ |
| Bluetooth | Bluetooth 5.0 (`hci0`) | ✅ |
| Cellular Modem | 4G LTE PUBCP + SIPC (`wwan0..13`, AT OK) | ✅ |
| SIM Detection | Dual Nano-SIM (untested, no SIM) | ❌ |
| Cellular Calls | Voice calls (untested, no SIM) | ❌ |
| Cellular Data | Mobile internet (untested, no SIM) | ❌ |
| SMS | Text messaging (untested, no SIM) | ❌ |
| GPS / GNSS | `/dev/gnss0` NMEA streams, indoor no fix | ⚠️ |
| Audio | Dual stereo speakers (FS1599) | ✅ |
| Microphone | Internal mic (`arecord` / PipeWire) | ✅ |
| 3.5mm Audio Jack | UCM2 configured, jack untested | ❌ |
| Vibration Motor | `sc27xx-vibra` + feedbackd | ✅ |
| Sensors | Accel, gyro, mag, light, proximity | ✅ |
| Rear Camera | 13MP S5K3L6 (raw/TPG OK, slow preview) | ⚠️ |
| Front Camera | 8MP Hi-846 (raw/preview OK, raw AWB) | ⚠️ |
| Camera Flash | AW36515/OCP8137 (`i2c5@0x63`, off by default) | ⚠️ |
| Video Decode | VSP H.264 stateless (`/dev/video0`) | ✅ |
| Reboot / Poweroff | Works cleanly | ✅ |
| Suspend | Deep sleep masked intentionally | ❌ |
| Fingerprint Scanner | Side-mounted | ❌ |

# Detailed Status

## Display

| Feature | Notes | Status |
|---|---|---|
| Display Output | HD+ 720 × 1600 (TD4160) | ✅ |
| Refresh Rate | 60 / 90 / 120Hz | ✅ |
| Brightness Control | MIPI DCS `0x51` 12-bit | ✅ |
| Touchscreen | Synaptics TCM2 ZeroFlash (`spi3.0`) | ✅ |
| Multi-touch | Multi-touch support | ✅ |

## GPU

| Feature | Notes | Status |
|---|---|---|
| GPU Detection | ARM Mali-G57 MC1 (Panfrost) | ✅ |
| GPU Acceleration | Mesa / OpenGL ES | ✅ |
| Display Acceleration | GNOME 51.2 Wayland | ✅ |

## Sensors

| Feature | Notes | Status |
|---|---|---|
| Accelerometer | `sprd-shub` (`mxc4005`) | ✅ |
| Gyroscope | `sprd-shub` (`virtual_gyro`) | ✅ |
| Magnetometer | `sprd-shub` (`qmc6308`) | ✅ |
| Compass | `sprd-shub-compass` | ✅ |
| Light Sensor | `sprd-shub` (`stk3335-x`, auto-brightness) | ✅ |
| Proximity Sensor | `sprd-shub` (`stk3335-x`) | ✅ |

## Connectivity

| Feature | Notes | Status |
|---|---|---|
| Wi-Fi (2.4GHz) | Marlin3 SC2355, stable via NetworkManager | ✅ |
| Wi-Fi (5GHz) | VHT80 packet loss / high latency | ⚠️ |
| Bluetooth | `btsprdsipc` (`hci0`) | ✅ |
| GPS / GNSS | `/dev/gnss0` NMEA (daemon disabled) | ⚠️ |
| Cellular Modem | PUBCP + Trusty AVB + SIPC (`AT` OK) | ✅ |
| Dual SIM | Dual Nano-SIM (no SIM tested) | ❌ |
| SIM Detection | No SIM tested | ❌ |
| Cellular Data | No SIM tested | ❌ |
| Cellular Calls | No SIM tested | ❌ |
| SMS | No SIM tested | ❌ |

## USB

| Feature | Notes | Status |
|---|---|---|
| USB Type-C | USB 2.0 peripheral | ✅ |
| USB Charging | Device charging | ✅ |
| USB Data Transfer | NCM `usb0` (`192.168.7.2`) + `ttyGS0` | ✅ |
| USB Host | OTG support | ❌ |

## Audio

| Feature | Notes | Status |
|---|---|---|
| Bottom Speaker | FS1599 (`0x34`) | ✅ |
| Top Speaker | FS1599 (`0x35`) | ✅ |
| Internal Microphone | `arecord` + PipeWire | ✅ |
| 3.5mm Audio Jack | UCM2 configured, not tested with headset | ❌ |
| Audio Output | Stereo speaker audio | ✅ |

## Storage

| Feature | Notes | Status |
|---|---|---|
| eMMC Storage | 64GB / 128GB variants | ✅ |
| microSD | `mmc1` (untested with card) | ❌ |

## Power

| Feature | Notes | Status |
|---|---|---|
| Battery Detection | 5000mAh (`sc2730_fgu`) | ✅ |
| Battery Percentage | Battery reporting | ✅ |
| Charging Detection | SC76930 (`i2c6@0x6a`) | ✅ |
| Power Button | Short: screen off/on, Long: poweroff | ✅ |
| Deep Sleep / Suspend | Intentionally disabled | ❌ |
| Vibration Motor | `sc27xx-vibra` | ✅ |

## Cameras

| Feature | Notes | Status |
|---|---|---|
| Main Camera | 13MP Samsung S5K3L6 (`i2c0@0x10`) | ⚠️ |
| Front Camera | 8MP SK Hynix Hi-846 (`i2c1@0x23`) | ⚠️ |
| Camera Flash | AW36515 / OCP8137 (`i2c5@0x63`, off by default) | ⚠️ |
| Camera Interface | V4L2 / `sprd-camsys` | ✅ |

## Boot Progress

| Milestone | Status |
|---|---|
| Bootloader (`boot_b` / `vendor_boot_b`) | ✅ |
| Linux Kernel (`7.1.0-rc1`) | ✅ |
| Systemd Init | ✅ |
| SSH over USB / Wi-Fi | ✅ |
| Wayland Display Server | ✅ |
| GNOME 51.2 Desktop | ✅ |

---

## Status Legend

- ✅ Working
- ⚠️ Partially working
- ❌ Not working / Not reached / Not confirmed
