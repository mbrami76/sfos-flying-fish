// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Michele Brami

// REQ-UX-001: a virtual touch screen for the emulator tests, so that the application is started
// and used by taps. Reads "tap X Y", "hold X Y", "swipe X1 Y1 X2 Y2" and "quit" from a named pipe,
// in pixels of the default emulator display. Run as root on the emulator only.
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define WIDTH 720
#define HEIGHT 1600

static const char path[] = "/tmp/ff-touch.fifo";
static int fd, contacts;

static void event(int type, int code, int value)
{
    struct input_event e;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.code = code;
    e.value = value;
    if (write(fd, &e, sizeof e) < 0) exit(1);
}

static void sync_events(void) { event(EV_SYN, SYN_REPORT, 0); }

static void move_to(int x, int y)
{
    event(EV_ABS, ABS_MT_POSITION_X, x);
    event(EV_ABS, ABS_MT_POSITION_Y, y);
}

static void down(int x, int y)
{
    event(EV_ABS, ABS_MT_SLOT, 0);
    event(EV_ABS, ABS_MT_TRACKING_ID, ++contacts);
    move_to(x, y);
    event(EV_KEY, BTN_TOUCH, 1);
    sync_events();
}

static void up(void)
{
    event(EV_ABS, ABS_MT_SLOT, 0);
    event(EV_ABS, ABS_MT_TRACKING_ID, -1);
    event(EV_KEY, BTN_TOUCH, 0);
    sync_events();
}

static void make_device(void)
{
    static const int axes[] = {ABS_MT_SLOT, ABS_MT_TRACKING_ID, ABS_MT_POSITION_X, ABS_MT_POSITION_Y};
    struct uinput_user_dev device;
    int i;
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_KEYBIT, BTN_TOUCH);
    for (i = 0; i < 4; ++i) ioctl(fd, UI_SET_ABSBIT, axes[i]);
    ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);
    memset(&device, 0, sizeof device);
    strcpy(device.name, "ff-test-touch");
    device.id.bustype = BUS_VIRTUAL;
    device.id.vendor = 1;
    device.id.product = 1;
    device.absmax[ABS_MT_SLOT] = 4;
    device.absmax[ABS_MT_TRACKING_ID] = 65535;
    device.absmax[ABS_MT_POSITION_X] = WIDTH - 1;
    device.absmax[ABS_MT_POSITION_Y] = HEIGHT - 1;
    if (write(fd, &device, sizeof device) != sizeof device || ioctl(fd, UI_DEV_CREATE) < 0) exit(2);
}

int main(void)
{
    fd = open("/dev/uinput", O_WRONLY);
    if (fd < 0) return 1;
    make_device();
    mkfifo(path, 0600);
    for (;;) {
        char line[128];
        FILE *commands = fopen(path, "r");
        if (!commands) return 3;
        while (fgets(line, sizeof line, commands)) {
            int x, y, x2, y2, i;
            if (!strncmp(line, "quit", 4)) {
                ioctl(fd, UI_DEV_DESTROY);
                unlink(path);
                return 0;
            }
            if (sscanf(line, "tap %d %d", &x, &y) == 2) {
                down(x, y);
                usleep(120000);
                up();
            } else if (sscanf(line, "hold %d %d", &x, &y) == 2) {
                down(x, y);
                usleep(1500000);
                up();
            } else if (sscanf(line, "swipe %d %d %d %d", &x, &y, &x2, &y2) == 4) {
                down(x, y);
                for (i = 1; i <= 20; ++i) {
                    usleep(15000);
                    move_to(x + (x2 - x) * i / 20, y + (y2 - y) * i / 20);
                    sync_events();
                }
                up();
            }
            usleep(300000);
        }
        fclose(commands);
    }
}
