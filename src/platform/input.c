#include "platform/dmfm.h"
#include "platform/input.h"

#include "platform/log.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static enum navinet_key translate(int code)
{
    switch (code) {
    case KEY_UP: return NK_UP;
    case KEY_DOWN: return NK_DOWN;
    case KEY_LEFT: return NK_LEFT;
    case KEY_RIGHT: return NK_RIGHT;
    case KEY_SPACE: return NK_A;
    case KEY_LEFTCTRL: return NK_B;
    case KEY_LEFTSHIFT: return NK_X;
    case KEY_LEFTALT: return NK_Y;
    case KEY_E: return NK_L1;
    case KEY_T: return NK_R1;
    case KEY_TAB: return NK_L2;
    case KEY_BACKSPACE: return NK_R2;
    case KEY_RIGHTCTRL: return NK_SELECT;
    case KEY_ENTER: return NK_START;
    case KEY_ESC: return NK_MENU;
    case KEY_POWER: return NK_POWER;
    default: return NK_UNKNOWN;
    }
}

const char *key_name(enum navinet_key key)
{
    switch (key) {
    case NK_UP: return "UP";
    case NK_DOWN: return "DOWN";
    case NK_LEFT: return "LEFT";
    case NK_RIGHT: return "RIGHT";
    case NK_A: return "A";
    case NK_B: return "B";
    case NK_X: return "X";
    case NK_Y: return "Y";
    case NK_L1: return "L1";
    case NK_R1: return "R1";
    case NK_L2: return "L2";
    case NK_R2: return "R2";
    case NK_SELECT: return "SELECT";
    case NK_START: return "START";
    case NK_MENU: return "MENU";
    case NK_POWER: return "POWER";
    default: return "UNKNOWN";
    }
}

int input_open(struct input *in, const char *path)
{
    dmfm_memset(in, 0, sizeof(*in));
    in->fd = -1;

    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        log_error("cannot open input %s: %s", path, strerror(errno));
        return -1;
    }
    if (ioctl(fd, EVIOCGNAME(sizeof(in->name) - 1), in->name) < 0) {
        snprintf(in->name, sizeof(in->name), "%s", path);
    }
    in->fd = fd;
    log_info("input %s: %s", path, in->name);
    return 0;
}

void input_close(struct input *in)
{
    if (in != NULL && in->fd >= 0) {
        close(in->fd);
    }
    if (in != NULL) {
        in->fd = -1;
        in->name[0] = '\0';
    }
}

int input_read(struct input *in, struct key_event *out)
{
    if (in == NULL || in->fd < 0) {
        return 0;
    }

    struct input_event ev;
    ssize_t n = read(in->fd, &ev, sizeof(ev));
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return 0;
        }
        log_error("input read failed: %s", strerror(errno));
        return -1;
    }
    if (n == 0) {
        return 0;
    }
    if (n != (ssize_t)sizeof(ev)) {
        return 0;
    }
    if (ev.type != EV_KEY) {
        return 0;
    }

    out->code = ev.code;
    out->key = translate(ev.code);
    out->pressed = ev.value != 0;
    return 1;
}
