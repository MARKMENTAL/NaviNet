#include "platform/dmfm.h"
#include "platform/input.h"

#include <assert.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

struct mapping {
    int code;
    enum navinet_key key;
};

static void write_events(const char *path, const struct input_event *events, size_t count)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    assert(fd >= 0);
    ssize_t written = write(fd, events, count * sizeof(*events));
    assert(written == (ssize_t)(count * sizeof(*events)));
    close(fd);
}

int main(void)
{
    static const struct mapping mappings[] = {
        {KEY_UP, NK_UP},         {KEY_DOWN, NK_DOWN},
        {KEY_LEFT, NK_LEFT},     {KEY_RIGHT, NK_RIGHT},
        {KEY_SPACE, NK_A},       {KEY_LEFTCTRL, NK_B},
        {KEY_LEFTSHIFT, NK_X},   {KEY_LEFTALT, NK_Y},
        {KEY_E, NK_L1},          {KEY_T, NK_R1},
        {KEY_TAB, NK_L2},        {KEY_BACKSPACE, NK_R2},
        {KEY_RIGHTCTRL, NK_SELECT},
        {KEY_ENTER, NK_START},   {KEY_ESC, NK_MENU},
        {KEY_POWER, NK_POWER},
    };
    const size_t n = sizeof(mappings) / sizeof(mappings[0]);

    struct input_event events[32];
    dmfm_memset(events, 0, sizeof(events));
    for (size_t i = 0; i < n; i++) {
        events[i].type = EV_KEY;
        events[i].code = (uint16_t)mappings[i].code;
        events[i].value = 1;
    }
    events[n].type = EV_KEY;
    events[n].code = 255; /* unmapped */
    events[n].value = 1;

    const char *path = "build/host/test_input.events";
    write_events(path, events, n + 1);

    struct input in;
    assert(input_open(&in, path) == 0);
    for (size_t i = 0; i < n; i++) {
        struct key_event ev;
        assert(input_read(&in, &ev) == 1);
        assert(ev.key == mappings[i].key);
        assert(ev.code == mappings[i].code);
        assert(ev.pressed);
    }
    struct key_event ev;
    assert(input_read(&in, &ev) == 1);
    assert(ev.key == NK_UNKNOWN);
    assert(ev.code == 255);
    assert(input_read(&in, &ev) == 0);
    input_close(&in);

    /* A release is not a press. */
    struct input_event release = {.type = EV_KEY, .code = KEY_SPACE, .value = 0};
    write_events(path, &release, 1);
    assert(input_open(&in, path) == 0);
    assert(input_read(&in, &ev) == 1);
    assert(ev.key == NK_A);
    assert(!ev.pressed);
    input_close(&in);

    printf("test_input: ok (%zu mappings)\n", n);
    return 0;
}
