#include "platform/dmfm.h"
#include "net/url.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void expect_resolve(const char *base, const char *ref, const char *want)
{
    struct url u;
    char err[128];
    char out[URL_MAX];
    assert(url_resolve(base, ref, &u, err, sizeof(err)) == 0);
    assert(url_to_string(&u, out, sizeof(out)) == 0);
    if (strcmp(out, want) != 0) {
        fprintf(stderr, "resolve %s + %s = %s, want %s\n", base, ref, out, want);
        assert(0);
    }
}

static void expect_bad_resolve(const char *base, const char *ref)
{
    struct url u;
    char err[128];
    assert(url_resolve(base, ref, &u, err, sizeof(err)) != 0);
}

int main(void)
{
    struct url u;
    char err[128];
    char out[URL_MAX];

    assert(url_parse_absolute("https://Example.COM:8443/a/b?x=1#frag", &u, err,
                              sizeof(err)) == 0);
    assert(strcmp(u.scheme, "https") == 0);
    assert(strcmp(u.host, "example.com") == 0);
    assert(u.port == 8443);
    assert(strcmp(u.path, "/a/b?x=1") == 0);
    assert(strcmp(u.fragment, "frag") == 0);
    assert(url_to_string(&u, out, sizeof(out)) == 0);
    assert(strcmp(out, "https://example.com:8443/a/b?x=1#frag") == 0);

    assert(url_parse_absolute("http://example.com", &u, err, sizeof(err)) == 0);
    assert(u.port == 80);
    assert(strcmp(u.path, "/") == 0);
    assert(url_to_string(&u, out, sizeof(out)) == 0);
    assert(strcmp(out, "http://example.com/") == 0);

    assert(url_parse_absolute("https://example.com?q=1", &u, err, sizeof(err)) == 0);
    assert(strcmp(u.path, "/?q=1") == 0);
    assert(url_to_string(&u, out, sizeof(out)) == 0);
    assert(strcmp(out, "https://example.com/?q=1") == 0);

    assert(url_parse_absolute("navinet://start", &u, err, sizeof(err)) == 0);
    assert(strcmp(u.scheme, "navinet") == 0);
    assert(strcmp(u.host, "start") == 0);
    assert(url_to_string(&u, out, sizeof(out)) == 0);
    assert(strcmp(out, "navinet://start") == 0);

    assert(url_normalize_input("example.com", &u, err, sizeof(err)) == 0);
    assert(url_to_string(&u, out, sizeof(out)) == 0);
    assert(strcmp(out, "https://example.com/") == 0);

    assert(url_normalize_input("  example.com/path  ", &u, err, sizeof(err)) == 0);
    assert(url_to_string(&u, out, sizeof(out)) == 0);
    assert(strcmp(out, "https://example.com/path") == 0);

    assert(url_normalize_input("http://example.com/a", &u, err, sizeof(err)) == 0);
    assert(strcmp(u.scheme, "http") == 0);
    assert(u.port == 80);

    assert(url_normalize_input("navinet://start", &u, err, sizeof(err)) == 0);
    assert(strcmp(u.scheme, "navinet") == 0);

    assert(url_normalize_input("not a url", &u, err, sizeof(err)) != 0);
    assert(url_normalize_input("", &u, err, sizeof(err)) != 0);
    assert(url_normalize_input("ftp://example.com/", &u, err, sizeof(err)) != 0);
    assert(url_normalize_input("https://", &u, err, sizeof(err)) != 0);
    assert(url_parse_absolute("http://example.com:99999/", &u, err, sizeof(err)) != 0);

    char huge[3000];
    dmfm_memset(huge, 'a', sizeof(huge) - 1);
    huge[sizeof(huge) - 1] = '\0';
    assert(url_normalize_input(huge, &u, err, sizeof(err)) != 0);

    const char *base = "https://example.com/a/b?x=1";
    expect_resolve(base, "c", "https://example.com/a/c");
    expect_resolve(base, "../d", "https://example.com/d");
    expect_resolve(base, "/e?q=2", "https://example.com/e?q=2");
    expect_resolve(base, "?z=3", "https://example.com/a/b?z=3");
    expect_resolve(base, "#frag", "https://example.com/a/b?x=1#frag");
    expect_resolve(base, "//other.com/p", "https://other.com/p");
    expect_resolve(base, "http://plain.org/x", "http://plain.org/x");
    expect_resolve(base, "", "https://example.com/a/b?x=1");
    expect_resolve(base, "c#f", "https://example.com/a/c#f");
    expect_resolve(base, "https://x.test", "https://x.test/");
    expect_resolve("http://example.com/dir/page.html", "sub/x.html",
                   "http://example.com/dir/sub/x.html");
    expect_bad_resolve(base, "mailto:a@b.example");
    expect_bad_resolve(base, "javascript:alert(1)");

    assert(url_parse_absolute("navinet://start", &u, err, sizeof(err)) == 0);
    assert(url_is_http(&u) == 0);
    struct url h;
    assert(url_parse_absolute("https://example.com/", &h, err, sizeof(err)) == 0);
    assert(url_is_http(&h) == 1);
    assert(url_default_port("https") == 443);
    assert(url_default_port("http") == 80);

    printf("test_url: ok\n");
    return 0;
}
