#ifndef NAVINET_PLATFORM_INPUT_H
#define NAVINET_PLATFORM_INPUT_H

#include <stdbool.h>

/*
 * The Miyoo Mini Plus exposes its buttons through gpio-keys on
 * /dev/input/event0. The physical buttons are mapped to these Linux keycodes:
 *
 *   D-pad      UP=103 DOWN=108 LEFT=105 RIGHT=106
 *   A          KEY_SPACE (57)
 *   B          KEY_LEFTCTRL (29)
 *   X          KEY_LEFTSHIFT (42)
 *   Y          KEY_LEFTALT (56)
 *   L1 / R1    KEY_E (18) / KEY_T (20)
 *   L2 / R2    KEY_TAB (15) / KEY_BACKSPACE (14)
 *   SELECT     KEY_RIGHTCTRL (97)
 *   START      KEY_ENTER (28)
 *   MENU       KEY_ESC (1)
 *
 * keymon (OnionOS) keeps reading the same device for its hotkeys. We open it
 * without EVIOCGRAB so both can coexist.
 */
enum navinet_key {
    NK_UNKNOWN = 0,
    NK_UP,
    NK_DOWN,
    NK_LEFT,
    NK_RIGHT,
    NK_A,
    NK_B,
    NK_X,
    NK_Y,
    NK_L1,
    NK_R1,
    NK_L2,
    NK_R2,
    NK_SELECT,
    NK_START,
    NK_MENU,
    NK_POWER
};

struct key_event {
    enum navinet_key key;
    int code;
    bool pressed;
};

struct input {
    int fd;
    char name[64];
};

int input_open(struct input *in, const char *path);
void input_close(struct input *in);

/* Returns 1 when an event was produced, 0 when the queue is empty, -1 on error. */
int input_read(struct input *in, struct key_event *out);

const char *key_name(enum navinet_key key);

#endif
