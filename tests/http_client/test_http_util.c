// Host test for applications_user/http_client/http_util.c
// Built with -fsanitize=address,undefined -fno-sanitize-recover=all.
#include "http_util.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int failures = 0;
#define CHECK(cond, msg)                                     \
    do {                                                     \
        if(!(cond)) {                                        \
            printf("FAIL: %s (line %d)\n", msg, __LINE__);   \
            failures++;                                      \
        }                                                    \
    } while(0)

static void test_url(void) {
    CHECK(http_url_is_valid("http://x"), "minimal http");
    CHECK(http_url_is_valid("https://example.com/path?q=1"), "https path");
    CHECK(http_url_is_valid("HTTP://Example.COM"), "case-insensitive scheme");
    CHECK(http_url_is_valid("HTTPS://a.b.c"), "upper https");
    CHECK(!http_url_is_valid(NULL), "null");
    CHECK(!http_url_is_valid(""), "empty");
    CHECK(!http_url_is_valid("ftp://host"), "wrong scheme");
    CHECK(!http_url_is_valid("http://"), "no host");
    CHECK(!http_url_is_valid("https://"), "no host https");
    CHECK(!http_url_is_valid("http:///path"), "slash host");
    CHECK(!http_url_is_valid("http://ex ample.com"), "space in host");
    CHECK(!http_url_is_valid("http://ex\tample"), "tab");
    CHECK(!http_url_is_valid("http://ex\nample"), "newline");
    CHECK(!http_url_is_valid("htt"), "too short");
    CHECK(!http_url_is_valid("http:/x"), "one slash");
    char ctl[] = "http://a\x01";
    CHECK(!http_url_is_valid(ctl), "control byte");
}

static void test_headers(void) {
    HttpHeader h[8];
    int n;

    n = http_headers_parse("", h, 8);
    CHECK(n == 0, "empty -> 0");
    n = http_headers_parse(NULL, h, 8);
    CHECK(n == 0, "null -> 0");

    n = http_headers_parse("Content-Type: application/json", h, 8);
    CHECK(n == 1, "one header count");
    CHECK(strcmp(h[0].name, "Content-Type") == 0, "name");
    CHECK(strcmp(h[0].value, "application/json") == 0, "value");

    n = http_headers_parse("A: 1\nB:2\n\nC :  3  \n", h, 8);
    CHECK(n == 3, "three with blanks/spacing");
    CHECK(strcmp(h[0].name, "A") == 0 && strcmp(h[0].value, "1") == 0, "h0");
    CHECK(strcmp(h[1].name, "B") == 0 && strcmp(h[1].value, "2") == 0, "h1 no space");
    CHECK(strcmp(h[2].name, "C") == 0 && strcmp(h[2].value, "3") == 0, "h2 trimmed");

    n = http_headers_parse("X: a\r\nY: b\r\n", h, 8);
    CHECK(n == 2, "crlf lines");
    CHECK(strcmp(h[0].value, "a") == 0, "crlf trimmed value");

    // value may contain colons
    n = http_headers_parse("Host: a:8080", h, 8);
    CHECK(n == 1 && strcmp(h[0].value, "a:8080") == 0, "colon in value");

    // malformed: no colon
    CHECK(http_headers_parse("justtext", h, 8) == -1, "no colon");
    // malformed: empty name
    CHECK(http_headers_parse(": value", h, 8) == -1, "empty name");
    CHECK(http_headers_parse("   : value", h, 8) == -1, "spaces name");
    // too many for max
    CHECK(http_headers_parse("A:1\nB:2\nC:3", h, 2) == -1, "overflow max");

    // over-long name / value
    char big[400];
    memset(big, 'x', sizeof(big));
    big[sizeof(big) - 1] = '\0';
    char line[500];
    snprintf(line, sizeof(line), "%s: v", big);
    CHECK(http_headers_parse(line, h, 8) == -1, "long name rejected");
    snprintf(line, sizeof(line), "Name: %s", big);
    CHECK(http_headers_parse(line, h, 8) == -1, "long value rejected");

    // exactly-fits name (NAME_CAP-1) accepted
    char justfit[HTTP_HDR_NAME_CAP];
    memset(justfit, 'a', HTTP_HDR_NAME_CAP - 1);
    justfit[HTTP_HDR_NAME_CAP - 1] = '\0';
    snprintf(line, sizeof(line), "%s: v", justfit);
    CHECK(http_headers_parse(line, h, 8) == 1, "name at cap-1 ok");
}

static void test_netlist_roundtrip(void) {
    HttpNetEntry in[3];
    memset(in, 0, sizeof(in));
    strcpy(in[0].ssid, "HomeWiFi");
    strcpy(in[0].pw, "secret123");
    strcpy(in[1].ssid, "net with spaces");
    strcpy(in[1].pw, "");
    strcpy(in[2].ssid, "weird:1:2\nssid");
    strcpy(in[2].pw, "p:w\nx");

    char buf[512];
    size_t w = http_netlist_serialize(in, 3, buf, sizeof(buf));
    CHECK(w > 0, "serialize nonzero");

    HttpNetEntry out[8];
    int n = http_netlist_parse(buf, w, out, 8);
    CHECK(n == 3, "parse count");
    for(int i = 0; i < 3; i++) {
        CHECK(strcmp(in[i].ssid, out[i].ssid) == 0, "ssid roundtrip");
        CHECK(strcmp(in[i].pw, out[i].pw) == 0, "pw roundtrip");
    }

    // empty list
    CHECK(http_netlist_parse("", 0, out, 8) == 0, "empty parse 0");
    CHECK(http_netlist_serialize(in, 0, buf, sizeof(buf)) == 0, "serialize 0 entries");

    // single
    HttpNetEntry one;
    memset(&one, 0, sizeof(one));
    strcpy(one.ssid, "a");
    strcpy(one.pw, "b");
    w = http_netlist_serialize(&one, 1, buf, sizeof(buf));
    CHECK(strncmp(buf, "1:a1:b", 6) == 0 && w == 6, "exact encoding 1:a1:b");
}

static void test_netlist_malformed(void) {
    HttpNetEntry out[8];
    // Truncated length (no colon)
    CHECK(http_netlist_parse("5", 1, out, 8) == -1, "no colon");
    // Length exceeds remaining bytes
    CHECK(http_netlist_parse("5:ab", 4, out, 8) == -1, "len past end");
    // ssid too long (>32)
    CHECK(http_netlist_parse("33:xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx0:", 37, out, 8) == -1,
          "ssid too long");
    // pw too long marker (>63) - build "1:a64:" then it would need 64 bytes; declare 64
    CHECK(http_netlist_parse("1:a64:", 6, out, 8) == -1, "pw len too big rejected");
    // no digits
    CHECK(http_netlist_parse(":x", 2, out, 8) == -1, "no digits");
    // overflow max entries
    CHECK(http_netlist_parse("1:a1:b1:a1:b", 12, out, 1) == -1, "too many for max");
    // valid two
    CHECK(http_netlist_parse("1:a1:b1:c1:d", 12, out, 8) == 2, "two valid");
}

static void test_serialize_tight(void) {
    HttpNetEntry one;
    memset(&one, 0, sizeof(one));
    strcpy(one.ssid, "abcde");
    strcpy(one.pw, "xyz");
    char buf[8];
    // needs "5:abcde3:xyz" = 12 bytes; cap 8 -> should fail cleanly, return 0
    size_t w = http_netlist_serialize(&one, 1, buf, sizeof(buf));
    CHECK(w == 0, "tight buffer returns 0");
}

static void fuzz(void) {
    // Feed random bytes to every parser; must never crash / UB and must
    // return a sane count or -1.
    unsigned int seed = 0x1234abcdu;
    char buf[300];
    HttpNetEntry nets[8];
    HttpHeader hdrs[8];
    for(int iter = 0; iter < 300000; iter++) {
        seed = seed * 1103515245u + 12345u;
        size_t len = (seed >> 3) % (sizeof(buf) - 1);
        for(size_t i = 0; i < len; i++) {
            seed = seed * 1103515245u + 12345u;
            // bias toward digits/colon so netlist parser explores deeper paths
            unsigned int r = (seed >> 5) % 10;
            if(r < 3)
                buf[i] = (char)('0' + ((seed >> 9) % 10));
            else if(r < 4)
                buf[i] = ':';
            else
                buf[i] = (char)((seed >> 9) & 0xff);
        }
        buf[len] = '\0';

        int n = http_netlist_parse(buf, len, nets, 8);
        CHECK(n >= -1 && n <= 8, "netlist fuzz range");
        n = http_headers_parse(buf, hdrs, 8);
        CHECK(n >= -1 && n <= 8, "headers fuzz range");
        (void)http_url_is_valid(buf);

        // Re-serialize whatever parsed, then re-parse: must be stable.
        int pn = http_netlist_parse(buf, len, nets, 8);
        if(pn > 0) {
            char out[600];
            size_t w = http_netlist_serialize(nets, pn, out, sizeof(out));
            if(w > 0) {
                HttpNetEntry back[8];
                int bn = http_netlist_parse(out, w, back, 8);
                CHECK(bn == pn, "reserialize stable count");
            }
        }
    }
}

int main(void) {
    test_url();
    test_headers();
    test_netlist_roundtrip();
    test_netlist_malformed();
    test_serialize_tight();
    fuzz();
    if(failures) {
        printf("%d CHECK(s) FAILED\n", failures);
        return 1;
    }
    printf("ALL HTTP util tests passed\n");
    return 0;
}
