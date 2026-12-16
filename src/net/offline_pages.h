#ifndef NAVINET_NET_OFFLINE_PAGES_H
#define NAVINET_NET_OFFLINE_PAGES_H

#include "net/url.h"

#include <stdbool.h>
#include <stddef.h>

#define OFFLINE_PAGES_DIR_DEFAULT "/mnt/SDCARD/NaviNetPages"
#define OFFLINE_PATH_MAX 2048

/* Returns NAVINET_PAGES_DIR when set, otherwise /mnt/SDCARD/NaviNetPages. */
const char *offline_pages_dir(void);

bool offline_url_is_pages(const struct url *u);

/* Maps a navinet://pages/... URL to a safe filesystem path under the pages
 * root. Does not require the target to exist; rejects traversal/escapes. */
int offline_url_to_path(const char *url, char *out, size_t cap, char *err,
                        size_t errlen);

/* Resolves an existing offline path, verifies containment under the canonical
 * pages root, and returns its canonical path plus directory/size info. */
int offline_resolve_url(const char *url, char *out_path, size_t cap, bool *is_dir,
                        long long *file_size, char *err, size_t errlen);

/* Reads an offline file into a DMFM buffer (NUL-terminated) up to max_bytes. */
int offline_read_url(const char *url, size_t max_bytes, unsigned char **out,
                     size_t *out_len, char *err, size_t errlen);

#endif
