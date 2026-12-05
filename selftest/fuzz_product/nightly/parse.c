#include <string.h>

#include "parse.h"

/* The dictionary takes "NIGHTLY-WORD" and 0x4E1C from the code below, never "comment-word" from this comment. */
int parse_run(const uint8_t *data, size_t size) {
    static const char word[] = "NIGHTLY-WORD";
    if (size >= sizeof word - 1 && memcmp(data, word, sizeof word - 1) == 0) {
        return 1;
    }
    if (size >= 2 && (data[0] | data[1] << 8) == 0x4E1C) {
        return 2;
    }
    return size > 0 && data[0] == 'n' ? 3 : 0;
}
