#ifndef NAVINET_UI_BOOKMARKS_H
#define NAVINET_UI_BOOKMARKS_H

#include <stdbool.h>

#define BOOKMARKS_MAX 64

struct bookmark {
    char *url;
    char *title;
};

struct bookmark_list {
    struct bookmark *items;
    int count;
    int capacity;
};

void bookmarks_init(struct bookmark_list *list);
void bookmarks_free(struct bookmark_list *list);

/* Loads <data_dir>/bookmarks.txt, replacing any existing contents. Missing
 * files produce an empty list; malformed or extra entries are ignored. */
void bookmarks_load(struct bookmark_list *list);

bool bookmarks_contains(const struct bookmark_list *list, const char *url);

/* Toggles url in memory. Returns 1 when added, 0 when removed, -1 on error or
 * when the list is full. */
int bookmarks_toggle(struct bookmark_list *list, const char *url, const char *title);

/* Atomically writes the list to <data_dir>/bookmarks.txt. Returns 0 on
 * success. */
int bookmarks_save(const struct bookmark_list *list);

#endif
