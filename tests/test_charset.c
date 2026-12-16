#include "platform/dmfm.h"
#include "net/charset.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    char buf[64];

    charset_from_content_type("text/html; charset=\"ISO-8859-1\"", buf, sizeof(buf));
    assert(strcmp(buf, "iso-8859-1") == 0);
    charset_from_content_type("text/html; charset=UTF-8", buf, sizeof(buf));
    assert(strcmp(buf, "utf-8") == 0);
    charset_from_content_type("text/html", buf, sizeof(buf));
    assert(buf[0] == '\0');
    charset_from_content_type(NULL, buf, sizeof(buf));
    assert(buf[0] == '\0');

    const char *meta1 = "<html><head><meta charset=\"windows-1252\"></head>";
    charset_sniff_html((const unsigned char *)meta1, strlen(meta1), buf, sizeof(buf));
    assert(strcmp(buf, "windows-1252") == 0);

    const char *meta2 =
        "<meta http-equiv=\"Content-Type\" content=\"text/html; charset=iso-8859-1\">";
    charset_sniff_html((const unsigned char *)meta2, strlen(meta2), buf, sizeof(buf));
    assert(strcmp(buf, "iso-8859-1") == 0);

    const unsigned char good_utf8[] = {'c', 'a', 'f', 0xc3, 0xa9};
    const unsigned char bad_utf8[] = {0xc3, 0x28};
    assert(utf8_valid(good_utf8, sizeof(good_utf8)) == 1);
    assert(utf8_valid(bad_utf8, sizeof(bad_utf8)) == 0);

    size_t out_len = 0;
    const unsigned char latin1[] = {'c', 'a', 'f', 0xe9};
    char *utf8 = charset_to_utf8(latin1, sizeof(latin1), "iso-8859-1", &out_len);
    assert(utf8 != NULL);
    assert(out_len == 5);
    assert(strcmp(utf8, "caf\xc3\xa9") == 0);
    DMFM_FREE(utf8);

    /* No hint and invalid UTF-8: fall back to Latin-1. */
    utf8 = charset_to_utf8(latin1, sizeof(latin1), NULL, &out_len);
    assert(utf8 != NULL);
    assert(strcmp(utf8, "caf\xc3\xa9") == 0);
    DMFM_FREE(utf8);

    /* Valid UTF-8 passes through even without a hint. */
    utf8 = charset_to_utf8(good_utf8, sizeof(good_utf8), "", &out_len);
    assert(utf8 != NULL);
    assert(out_len == sizeof(good_utf8));
    assert(memcmp(utf8, good_utf8, sizeof(good_utf8)) == 0);
    DMFM_FREE(utf8);

    /* CP1252 curly quotes. */
    const unsigned char cp1252[] = {0x93, 'x', 0x94};
    utf8 = charset_to_utf8(cp1252, sizeof(cp1252), "windows-1252", &out_len);
    assert(utf8 != NULL);
    assert(out_len == 7);
    assert(memcmp(utf8, "\xe2\x80\x9cx\xe2\x80\x9d", 7) == 0);
    DMFM_FREE(utf8);

    /* Empty input still yields an empty NUL-terminated string. */
    utf8 = charset_to_utf8(NULL, 0, "utf-8", &out_len);
    assert(utf8 != NULL);
    assert(out_len == 0 && utf8[0] == '\0');
    DMFM_FREE(utf8);

    printf("test_charset: ok\n");
    return 0;
}
