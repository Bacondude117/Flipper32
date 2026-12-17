#include "archive_text.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static size_t clean(const char* in, bool mid, char* out) {
    size_t n = strlen(in);
    memcpy(out, in, n);
    n = archive_text_clean((uint8_t*)out, n, mid);
    out[n] = '\0';
    return n;
}

int main(void) {
    assert(archive_is_text_extension(".txt"));
    assert(archive_is_text_extension(".md"));
    assert(archive_is_text_extension(".log"));
    assert(archive_is_text_extension(".csv"));
    assert(archive_is_text_extension(".LOG"));
    assert(archive_is_text_extension(".Csv"));
    assert(!archive_is_text_extension(".sub"));
    assert(!archive_is_text_extension(".fap"));
    assert(!archive_is_text_extension(""));
    assert(!archive_is_text_extension(".logs"));

    assert(archive_text_read_offset(0, 100) == 0);
    assert(archive_text_read_offset(100, 100) == 0);
    assert(archive_text_read_offset(101, 100) == 1);
    assert(archive_text_read_offset(50000, 16384) == 50000 - 16384);

    char out[64];
    assert(clean("a,b\r\nc\td\n", false, out) == 8 && strcmp(out, "a,b\nc d\n") == 0);
    assert(clean("\x1b#x", false, out) == 3 && strcmp(out, "?#x") == 0);
    assert(clean("tial\nnext\n", true, out) == 5 && strcmp(out, "next\n") == 0);
    assert(clean("no newline", true, out) == 0);
    assert(clean("", true, out) == 0);

    uint8_t nul[] = {'a', 0, 'b'};
    assert(archive_text_clean(nul, 3, false) == 3 && nul[1] == '?');

    puts("archive_text: ok");
    return 0;
}
