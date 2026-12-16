#include "platform/dmfm.h"
#include "ui/bookmarks.h"

#include "platform/log.h"
#include "ui/storage.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_str(const char *s)
{
    return s != NULL ? dmfm_strdup(s) : NULL;
}

void bookmarks_init(struct bookmark_list *list)
{
    if (list == NULL) {
        return;
    }
    dmfm_memset(list, 0, sizeof(*list));
}

void bookmarks_free(struct bookmark_list *list)
{
    if (list == NULL) {
        return;
    }
    for (int i = 0; i < list->count; i++) {
        DMFM_FREE(list->items[i].url);
        DMFM_FREE(list->items[i].title);
    }
    DMFM_FREE(list->items);
    dmfm_memset(list, 0, sizeof(*list));
}

static char *sanitize_title(const char *title, const char *url)
{
    const char *src = (title != NULL && title[0] != '\0') ? title
                                                          : (url != NULL ? url : "");
    if (src[0] == '\0') {
        return dup_str("");
    }
    size_t len = strlen(src);
    char *out = dmfm_malloc(len + 1);
    if (out == NULL) {
        return NULL;
    }
    size_t used = 0;
    bool pending_space = false;
    for (const unsigned char *p = (const unsigned char *)src; *p != '\0'; p++) {
        unsigned char c = *p;
        if (c == '\t' || c == '\r' || c == '\n' || c < 0x20) {
            if (used > 0) {
                pending_space = true;
            }
            continue;
        }
        if (pending_space) {
            out[used++] = ' ';
            pending_space = false;
        }
        out[used++] = (char)c;
    }
    while (used > 0 && out[used - 1] == ' ') {
        used--;
    }
    if (used == 0) {
        DMFM_FREE(out);
        return dup_str(url != NULL && url[0] != '\0' ? url : "");
    }
    out[used] = '\0';
    return out;
}

static int list_append(struct bookmark_list *list, const char *url, const char *title)
{
    if (list == NULL || url == NULL || url[0] == '\0') {
        return -1;
    }
    if (list->count >= BOOKMARKS_MAX) {
        return -1;
    }
    if (list->count >= list->capacity) {
        int cap = list->capacity == 0 ? 8 : list->capacity * 2;
        if (cap > BOOKMARKS_MAX) {
            cap = BOOKMARKS_MAX;
        }
        struct bookmark *p = dmfm_realloc(list->items, (size_t)cap * sizeof(*p));
        if (p == NULL) {
            return -1;
        }
        list->items = p;
        list->capacity = cap;
    }
    char *url_copy = dup_str(url);
    char *title_copy = sanitize_title(title, url);
    if (url_copy == NULL || title_copy == NULL) {
        DMFM_FREE(url_copy);
        DMFM_FREE(title_copy);
        return -1;
    }
    list->items[list->count].url = url_copy;
    list->items[list->count].title = title_copy;
    list->count++;
    return 0;
}

static void strip_eol(char *line)
{
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
}

static bool url_valid_line(const char *url)
{
    if (url == NULL || url[0] == '\0') {
        return false;
    }
    for (const unsigned char *p = (const unsigned char *)url; *p != '\0'; p++) {
        if (*p <= 0x20 || *p == 0x7f) {
            return false;
        }
    }
    return true;
}

void bookmarks_load(struct bookmark_list *list)
{
    if (list == NULL) {
        return;
    }
    bookmarks_free(list);
    char path[512];
    ui_data_path(path, sizeof(path), "bookmarks.txt");
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return;
    }
    char line[4096];
    while (fgets(line, sizeof(line), f) != NULL) {
        if (strchr(line, '\n') == NULL && !feof(f)) {
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {
            }
            continue;
        }
        strip_eol(line);
        if (line[0] == '\0') {
            continue;
        }
        char *tab = strchr(line, '\t');
        if (tab != NULL) {
            *tab = '\0';
        }
        if (!url_valid_line(line)) {
            continue;
        }
        if (bookmarks_contains(list, line)) {
            continue;
        }
        const char *title = (tab != NULL && tab[1] != '\0') ? tab + 1 : line;
        if (list_append(list, line, title) != 0) {
            break;
        }
    }
    fclose(f);
}

bool bookmarks_contains(const struct bookmark_list *list, const char *url)
{
    if (list == NULL || url == NULL) {
        return false;
    }
    for (int i = 0; i < list->count; i++) {
        if (list->items[i].url != NULL && strcmp(list->items[i].url, url) == 0) {
            return true;
        }
    }
    return false;
}

int bookmarks_toggle(struct bookmark_list *list, const char *url, const char *title)
{
    if (list == NULL || url == NULL || url[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < list->count; i++) {
        if (list->items[i].url != NULL && strcmp(list->items[i].url, url) == 0) {
            DMFM_FREE(list->items[i].url);
            DMFM_FREE(list->items[i].title);
            if (i + 1 < list->count) {
                dmfm_memmove(&list->items[i], &list->items[i + 1],
                        (size_t)(list->count - i - 1) * sizeof(list->items[0]));
            }
            list->count--;
            return 0;
        }
    }
    if (list_append(list, url, title) != 0) {
        return -1;
    }
    return 1;
}

int bookmarks_save(const struct bookmark_list *list)
{
    if (list == NULL) {
        return -1;
    }
    if (ui_data_ensure_dir() != 0) {
        log_error("cannot create data dir %s: %s", ui_data_dir(), strerror(errno));
        return -1;
    }
    char path[512];
    char tmp_path[520];
    ui_data_path(path, sizeof(path), "bookmarks.txt");
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    FILE *f = fopen(tmp_path, "w");
    if (f == NULL) {
        log_error("cannot write bookmarks %s: %s", tmp_path, strerror(errno));
        return -1;
    }
    bool failed = false;
    for (int i = 0; i < list->count; i++) {
        const char *url = list->items[i].url != NULL ? list->items[i].url : "";
        const char *title = list->items[i].title != NULL ? list->items[i].title : "";
        if (fprintf(f, "%s\t%s\n", url, title) < 0) {
            failed = true;
            break;
        }
    }
    if (fclose(f) != 0) {
        failed = true;
    }
    if (failed) {
        log_error("cannot finish bookmarks %s", tmp_path);
        remove(tmp_path);
        return -1;
    }
    if (rename(tmp_path, path) != 0) {
        log_error("cannot replace bookmarks %s: %s", path, strerror(errno));
        remove(tmp_path);
        return -1;
    }
    return 0;
}
