// SPDX-License-Identifier: GPL-2.0
// KL4 Power button daemon: short press toggles screen blank/backlight via Mutter PowerSaveMode + bl_power,
// long press (>= 1.8s) runs systemctl poweroff cleanly.
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BL_POWER_PATH "/sys/class/backlight/31100000.dsi.0/bl_power"
#define BL_BRIGHT_PATH "/sys/class/backlight/31100000.dsi.0/brightness"

static int read_int(const char *path, int def) {
    char buf[32] = {0};
    int fd = open(path, O_RDONLY);
    if (fd < 0) return def;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    return n > 0 ? atoi(buf) : def;
}

static void write_str(const char *path, const char *s) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return;
    (void)write(fd, s, strlen(s));
    close(fd);
}

static void set_screen(int on) {
    int rc;
    if (on) {
        rc = system("su - KSN -c 'DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1001/bus "
                    "gdbus call --session --dest org.gnome.Mutter.DisplayConfig "
                    "--object-path /org/gnome/Mutter/DisplayConfig "
                    "--method org.freedesktop.DBus.Properties.Set "
                    "org.gnome.Mutter.DisplayConfig PowerSaveMode \"<int32 0>\"' >/dev/null 2>&1");
        (void)rc;
        write_str(BL_POWER_PATH, "0\n");
    } else {
        write_str(BL_POWER_PATH, "4\n");
        rc = system("su - KSN -c 'DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1001/bus "
                    "gdbus call --session --dest org.gnome.Mutter.DisplayConfig "
                    "--object-path /org/gnome/Mutter/DisplayConfig "
                    "--method org.freedesktop.DBus.Properties.Set "
                    "org.gnome.Mutter.DisplayConfig PowerSaveMode \"<int32 3>\"' >/dev/null 2>&1");
        (void)rc;
    }
}

static int screen_is_on(void) {
    int bl = read_int(BL_POWER_PATH, 0);
    if (bl != 0)
        return 0;
    FILE *p = popen("su - KSN -c 'DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1001/bus "
                    "gdbus call --session --dest org.gnome.Mutter.DisplayConfig "
                    "--object-path /org/gnome/Mutter/DisplayConfig "
                    "--method org.freedesktop.DBus.Properties.Get "
                    "org.gnome.Mutter.DisplayConfig PowerSaveMode' 2>/dev/null", "r");
    if (!p)
        return 1;
    char buf[64] = {0};
    (void)fgets(buf, sizeof(buf), p);
    pclose(p);
    if (strstr(buf, "<3>") || strstr(buf, "<1>") || strstr(buf, "<2>"))
        return 0;
    return 1;
}

static uint64_t ev_ms(const struct input_event *ev) {
    return (uint64_t)ev->input_event_sec * 1000ULL + (uint64_t)ev->input_event_usec / 1000ULL;
}

int main(int argc, char **argv) {
    const char *dev = argc > 1 ? argv[1] : "/dev/input/event0";
    int fd = open(dev, O_RDONLY);
    if (fd < 0) {
        perror("open input");
        return 1;
    }

    uint64_t press_ms = 0;
    struct input_event ev;
    while (read(fd, &ev, sizeof(ev)) == sizeof(ev)) {
        if (ev.type != EV_KEY || ev.code != KEY_POWER)
            continue;
        if (ev.value == 1) {
            press_ms = ev_ms(&ev);
        } else if (ev.value == 0 && press_ms != 0) {
            uint64_t held = ev_ms(&ev) - press_ms;
            press_ms = 0;
            if (held >= 1800) {
                fprintf(stderr, "kl4-power-btn: long press (%llums) -> poweroff\n",
                        (unsigned long long)held);
                (void)system("systemctl poweroff");
            } else {
                int on = screen_is_on();
                fprintf(stderr, "kl4-power-btn: short press (%llums) -> screen %s\n",
                        (unsigned long long)held, on ? "OFF" : "ON");
                set_screen(!on);
            }
        }
    }
    close(fd);
    return 0;
}
