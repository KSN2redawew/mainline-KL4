# Flashing

## Requirements
- Unlocked bootloader on **TECNO Spark Go 1 (KL4)**
- `platform-tools` (`fastboot`) on Windows/Linux
- Release archive `KL4-ArchLinux-GNOME-Release.zip` from [Releases](https://github.com/KSN2redawew/mainline-KL4/releases)

> Flashing `userdata` erases all Android user data.

## Steps
1. Extract `KL4-ArchLinux-GNOME-Release.zip`.
2. Reboot phone into **fastbootd** (userspace fastboot):
   ```sh
   fastboot reboot fastboot
   ```
3. Check active slot:
   ```sh
   fastboot getvar current-slot
   ```
   If it prints `a`, switch to `b`:
   ```sh
   fastboot set_active b
   ```
4. First-time flash only (if AVB blocks booting, run from regular **bootloader** fastboot):
   ```sh
   fastboot --disable-verity --disable-verification flash vbmeta_b vbmeta_disabled.img
   ```
   Skip this if AVB is already disabled.
5. From **fastbootd**, run `FLASH.bat` (Windows) or flash manually:
   ```sh
   fastboot flash boot_b boot_kl4.img
   fastboot flash vendor_boot_b vendor_boot_kl4.img
   fastboot flash dtbo_b dtbo_empty.img
   fastboot flash init_boot_b init_boot_empty.img
   fastboot flash userdata userdata_kl4_gnome.img
   fastboot reboot
   ```
6. Wait ~20–30 seconds on first boot (root filesystem expands automatically to fill `userdata`).

## Default Login
| User | Password |
|---|---|
| `KSN` | `1` |
| `root` | `1` |
