# Post-Install & Usage

## Wi-Fi & Bluetooth
- Both are enabled on boot and managed directly in **GNOME Settings**.
- Use a **2.4 GHz** Wi-Fi network for best stability (5 GHz VHT80 currently has packet loss/high latency).
- Wi-Fi power saving is disabled by default.

## Installing Packages
Once connected to Wi-Fi:
```sh
sudo pacman -Syu
sudo pacman -S fastfetch htop nano git
```

If pacman complains about keys:
```sh
sudo pacman-key --init
sudo pacman-key --populate archlinuxarm
```

## Power Button
- **Short press**: toggles screen & backlight off/on (USB/SSH stays alive)
- **Long press (≥ 1.8 s)**: clean `poweroff`

## Cameras (optional)
Cameras are loaded on demand to save power:
```sh
kl4-frontcam   # Hi-846 front camera preview
kl4-rearcam    # Samsung S5K3L6 rear camera preview
```
Press `Ctrl+C` to stop preview.

## Disabled by Default
- **Modem 4G (`kl4-modem.service`)**: requires your own device NV files (`l_fixnv.bin`, `l_runtimenv.bin`).
- **Flash LED (`leds-aw36515`)**: driver is in repo, disabled by default.
- **Background GNSS (`kl4-gnss-nmea.service`)**: disabled by default because continuous reads trigger WCN instability; `/dev/gnss0` still works on demand.
- **Suspend (deep sleep)**: masked intentionally.
