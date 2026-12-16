#ifndef NAVINET_NET_DOWNLOAD_H
#define NAVINET_NET_DOWNLOAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

struct document;

#define DOWNLOAD_DIR_DEFAULT "/mnt/SDCARD/NaviNetDownloads"
#define DOWNLOAD_MAX_BYTES (64u * 1024u * 1024u)
#define DOWNLOAD_NAME_MAX 160
#define DOWNLOAD_PATH_MAX 512

struct download_result {
    char filename[DOWNLOAD_NAME_MAX];
    char saved_path[DOWNLOAD_PATH_MAX];
    size_t bytes;
};

/* Returns NAVINET_DOWNLOAD_DIR when set, otherwise /mnt/SDCARD/NaviNetDownloads. */
const char *download_dir(void);

int download_ensure_dir(char *err, size_t errlen);

/* Picks and sanitizes a safe filename from Content-Disposition, the final URL
 * basename, or a MIME-type fallback. */
int download_pick_filename(const char *url, const char *content_type,
                           const char *content_disposition, char *out,
                           size_t out_cap);

/* Ensures the download directory and creates an exclusive temp file/final
 * path pair. The caller streams bytes into *file and then calls download_commit
 * or download_abort. */
int download_begin(const char *url, const char *content_type,
                   const char *content_disposition, char *saved_path,
                   size_t saved_cap, char *temp_path, size_t temp_cap,
                   char *filename, size_t filename_cap, FILE **file, char *err,
                   size_t errlen);

void download_abort(const char *temp_path, FILE **file);
int download_commit(const char *temp_path, const char *saved_path, FILE **file,
                    char *err, size_t errlen);

struct document *download_result_document(const char *url, const char *saved_path,
                                          const char *filename, size_t bytes);

#endif
