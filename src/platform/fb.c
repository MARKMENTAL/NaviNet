#include "platform/dmfm.h"
#include "platform/fb.h"

#include "platform/log.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static int fb_check_format(const struct fb *fb, const struct fb_var_screeninfo *vi)
{
    if (fb->bpp != 32) {
        log_error("unsupported fb depth: %d bpp (expected 32)", fb->bpp);
        return -1;
    }
    if (vi->red.offset != 16 || vi->green.offset != 8 || vi->blue.offset != 0) {
        log_error("unexpected fb pixel layout: R%d G%d B%d",
                  vi->red.offset, vi->green.offset, vi->blue.offset);
        return -1;
    }
    return 0;
}

int fb_open(struct fb *fb, const char *path, bool rotate)
{
    dmfm_memset(fb, 0, sizeof(*fb));
    fb->fd = -1;
    fb->rotate = rotate;

    int fd = open(path, O_RDWR);
    if (fd < 0) {
        log_error("cannot open framebuffer %s: %s", path, strerror(errno));
        return -1;
    }

    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    struct stat st;
    dmfm_memset(&vi, 0, sizeof(vi));
    dmfm_memset(&fi, 0, sizeof(fi));
    if (fstat(fd, &st) != 0) {
        dmfm_memset(&st, 0, sizeof(st));
    }

    size_t map_size = 0;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) == 0 &&
        ioctl(fd, FBIOGET_FSCREENINFO, &fi) == 0) {
        fb->bpp = (int)vi.bits_per_pixel;
        if (fb_check_format(fb, &vi) != 0) {
            close(fd);
            return -1;
        }
        fb->width = (int)vi.xres;
        fb->height = (int)vi.yres;
        fb->stride_bytes = (int)fi.line_length;
        fb->xoffset = (int)vi.xoffset;
        fb->yoffset = (int)vi.yoffset;
        map_size = fi.smem_len;
        if (map_size == 0) {
            map_size = (size_t)fb->stride_bytes * (size_t)(vi.yres_virtual ? vi.yres_virtual : vi.yres);
        }
    } else if (S_ISREG(st.st_mode)) {
        /* Host bring-up: treat a plain file as a 640x480 XRGB surface. */
        fb->width = 640;
        fb->height = 480;
        fb->bpp = 32;
        fb->stride_bytes = fb->width * 4;
        fb->xoffset = 0;
        fb->yoffset = 0;
        fb->is_regular = true;
        size_t need = (size_t)fb->stride_bytes * (size_t)fb->height;
        if (st.st_size < (off_t)need) {
            if (ftruncate(fd, (off_t)need) != 0) {
                log_error("cannot grow fake framebuffer %s: %s", path, strerror(errno));
                close(fd);
                return -1;
            }
        }
        map_size = need;
    } else {
        log_error("cannot query framebuffer %s: %s", path, strerror(errno));
        close(fd);
        return -1;
    }

    if (fb->width <= 0 || fb->height <= 0 || fb->stride_bytes < fb->width * 4) {
        log_error("invalid framebuffer geometry: %dx%d stride %d",
                  fb->width, fb->height, fb->stride_bytes);
        close(fd);
        return -1;
    }
    if (map_size == 0) {
        map_size = (size_t)fb->stride_bytes * (size_t)fb->height;
    }

    void *mem = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) {
        log_error("mmap framebuffer failed: %s", strerror(errno));
        close(fd);
        return -1;
    }

    fb->back = dmfm_calloc((size_t)fb->width * (size_t)fb->height, sizeof(uint32_t));
    if (fb->back == NULL) {
        log_error("cannot allocate %dx%d backbuffer", fb->width, fb->height);
        munmap(mem, map_size);
        close(fd);
        return -1;
    }

    fb->fd = fd;
    fb->mem = mem;
    fb->map_size = map_size;

    log_info("framebuffer %s: %dx%d %dbpp stride=%d offset=%d,%d rotate=%d regular=%d",
             path, fb->width, fb->height, fb->bpp, fb->stride_bytes,
             fb->xoffset, fb->yoffset, fb->rotate ? 180 : 0, fb->is_regular);
    return 0;
}

void fb_close(struct fb *fb)
{
    if (fb == NULL) {
        return;
    }
    DMFM_FREE(fb->back);
    if (fb->mem != NULL && fb->map_size > 0) {
        munmap(fb->mem, fb->map_size);
    }
    if (fb->fd >= 0) {
        close(fb->fd);
    }
    dmfm_memset(fb, 0, sizeof(*fb));
    fb->fd = -1;
}

void fb_present_rect(struct fb *fb, int x, int y, int w, int h)
{
    if (fb == NULL || fb->mem == NULL || fb->back == NULL || w <= 0 || h <= 0) {
        return;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > fb->width) {
        w = fb->width - x;
    }
    if (y + h > fb->height) {
        h = fb->height - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }

    for (int ly = y; ly < y + h; ly++) {
        const uint32_t *src = fb->back + (size_t)ly * (size_t)fb->width + x;
        int py = fb->rotate ? (fb->height - 1 - ly) : ly;
        uint32_t *row = (uint32_t *)(fb->mem + (size_t)(py + fb->yoffset) * (size_t)fb->stride_bytes);
        if (fb->rotate) {
            uint32_t *dst = row + fb->xoffset + (fb->width - 1 - x);
            for (int i = 0; i < w; i++) {
                *dst-- = src[i];
            }
        } else {
            dmfm_memcpy(row + fb->xoffset + x, src, (size_t)w * sizeof(uint32_t));
        }
    }
}

void fb_present_all(struct fb *fb)
{
    if (fb == NULL) {
        return;
    }
    fb_present_rect(fb, 0, 0, fb->width, fb->height);
}
