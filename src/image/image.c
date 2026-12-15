#include "image/image.h"

#include <stdlib.h>
#include <string.h>

struct image *image_create(void)
{
    return calloc(1, sizeof(struct image));
}

void image_free(struct image *img)
{
    if (img == NULL) {
        return;
    }
    free(img->url);
    free(img->alt);
    free(img->fallback);
    free(img->pixels);
    free(img);
}

void image_set_url(struct image *img, const char *url)
{
    if (img == NULL) {
        return;
    }
    char *copy = url != NULL ? strdup(url) : NULL;
    free(img->url);
    img->url = copy;
}

void image_set_alt(struct image *img, const char *alt)
{
    if (img == NULL) {
        return;
    }
    char *copy = alt != NULL ? strdup(alt) : NULL;
    free(img->alt);
    img->alt = copy;
}

void image_set_fallback(struct image *img, const char *fallback)
{
    if (img == NULL) {
        return;
    }
    char *copy = fallback != NULL ? strdup(fallback) : NULL;
    free(img->fallback);
    img->fallback = copy;
}
