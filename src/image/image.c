#include "platform/dmfm.h"
#include "image/image.h"

#include <stdlib.h>
#include <string.h>

struct image *image_create(void)
{
    return dmfm_calloc(1, sizeof(struct image));
}

void image_free(struct image *img)
{
    if (img == NULL) {
        return;
    }
    DMFM_FREE(img->url);
    DMFM_FREE(img->alt);
    DMFM_FREE(img->fallback);
    DMFM_FREE(img->pixels);
    DMFM_FREE(img);
}

void image_set_url(struct image *img, const char *url)
{
    if (img == NULL) {
        return;
    }
    char *copy = url != NULL ? dmfm_strdup(url) : NULL;
    DMFM_FREE(img->url);
    img->url = copy;
}

void image_set_alt(struct image *img, const char *alt)
{
    if (img == NULL) {
        return;
    }
    char *copy = alt != NULL ? dmfm_strdup(alt) : NULL;
    DMFM_FREE(img->alt);
    img->alt = copy;
}

void image_set_fallback(struct image *img, const char *fallback)
{
    if (img == NULL) {
        return;
    }
    char *copy = fallback != NULL ? dmfm_strdup(fallback) : NULL;
    DMFM_FREE(img->fallback);
    img->fallback = copy;
}
