// Host test for TV-B-Gone's data dependency: the universal tv.ir database must
// parse and contain records named "Power" (the category the app sweeps). The
// counter mirrors how the firmware's brute-force library groups signals — by
// the record's `name:` value — so a passing count means the app has codes to
// send. Built with -fsanitize=address,undefined -fno-sanitize-recover=all.
//
// argv[1], if present, is a path to the real tv.ir to validate.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stddef.h>

// Count records in an IR library file whose `name:` value equals `target`.
// Tolerates leading spaces and a trailing '\r'. Pure, bounds-checked.
static int ir_count_named(const char* data, size_t len, const char* target) {
    size_t tlen = strlen(target);
    int count = 0;
    size_t i = 0;
    while(i < len) {
        // start of a line at i
        size_t eol = i;
        while(eol < len && data[eol] != '\n') eol++;
        size_t line = i;
        size_t ll = eol - i;
        if(ll > 0 && data[line + ll - 1] == '\r') ll--;

        // skip leading spaces/tabs
        size_t s = 0;
        while(s < ll && (data[line + s] == ' ' || data[line + s] == '\t')) s++;

        // match "name:"
        const char key[] = "name:";
        size_t klen = sizeof(key) - 1;
        if(ll - s >= klen && memcmp(data + line + s, key, klen) == 0) {
            size_t v = s + klen;
            while(v < ll && (data[line + v] == ' ' || data[line + v] == '\t')) v++;
            size_t vend = ll;
            while(vend > v && (data[line + vend - 1] == ' ' || data[line + vend - 1] == '\t'))
                vend--;
            size_t vlen = vend - v;
            if(vlen == tlen && memcmp(data + line + v, target, tlen) == 0) count++;
        }

        if(eol >= len) break;
        i = eol + 1;
    }
    return count;
}

static int failures = 0;
#define CHECK(cond, msg)                                   \
    do {                                                   \
        if(!(cond)) {                                      \
            printf("FAIL: %s (line %d)\n", msg, __LINE__); \
            failures++;                                    \
        }                                                  \
    } while(0)

static int count_str(const char* s, const char* target) {
    return ir_count_named(s, strlen(s), target);
}

static void test_basic(void) {
    const char* db =
        "Filetype: IR library file\nVersion: 1\n#\n"
        "name: Power\ntype: parsed\nprotocol: NEC\n#\n"
        "name: Vol_up\ntype: parsed\nprotocol: NEC\n#\n"
        "name: Power\ntype: raw\n";
    CHECK(count_str(db, "Power") == 2, "two Power");
    CHECK(count_str(db, "Vol_up") == 1, "one Vol_up");
    CHECK(count_str(db, "Mute") == 0, "no Mute");

    CHECK(count_str("", "Power") == 0, "empty");
    // "name:Power" with no space: value trims to "Power", so it counts.
    CHECK(count_str("name:Power", "Power") == 1, "no space after colon still matches");

    CHECK(count_str("  name:  Power  \n", "Power") == 1, "leading/trailing spaces");
    CHECK(count_str("name: Power\r\n", "Power") == 1, "crlf");
    CHECK(count_str("name: PowerX\n", "Power") == 0, "prefix not matched");
    CHECK(count_str("name: Pow\n", "Power") == 0, "shorter not matched");
    CHECK(count_str("xname: Power\n", "Power") == 0, "not at line start after trim");
    // last line without newline
    CHECK(count_str("name: Power", "Power") == 1, "no trailing newline");
}

static void fuzz(void) {
    unsigned int seed = 0xC0FFEEu;
    char buf[256];
    for(int it = 0; it < 200000; it++) {
        seed = seed * 1103515245u + 12345u;
        size_t len = (seed >> 7) % (sizeof(buf));
        for(size_t i = 0; i < len; i++) {
            seed = seed * 1103515245u + 12345u;
            unsigned int r = (seed >> 5) % 16;
            if(r < 6)
                buf[i] = "name: Power\n\r\t"[(seed >> 9) % 13];
            else
                buf[i] = (char)((seed >> 9) & 0xff);
        }
        int n = ir_count_named(buf, len, "Power");
        CHECK(n >= 0 && (size_t)n <= len, "fuzz count sane");
    }
}

static void test_real_file(const char* path) {
    FILE* f = fopen(path, "rb");
    if(!f) {
        printf("FAIL: cannot open real tv.ir at %s\n", path);
        failures++;
        return;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if(sz <= 0) {
        printf("FAIL: tv.ir empty\n");
        failures++;
        fclose(f);
        return;
    }
    char* data = malloc((size_t)sz);
    size_t rd = fread(data, 1, (size_t)sz, f);
    fclose(f);
    int power = ir_count_named(data, rd, "Power");
    printf("real tv.ir: %d Power records\n", power);
    CHECK(power >= 100, "real tv.ir has >=100 Power codes");
    free(data);
}

int main(int argc, char** argv) {
    test_basic();
    fuzz();
    if(argc > 1) test_real_file(argv[1]);
    if(failures) {
        printf("%d CHECK(s) FAILED\n", failures);
        return 1;
    }
    printf("ALL TV-B-Gone data tests passed\n");
    return 0;
}
