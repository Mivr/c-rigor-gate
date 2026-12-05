#include "arena.h"
#include "buffer.h"
#include "failure.h"
#include "file_io.h"
#include "json_write.h"
#include "vectors.h"

#include <stdio.h>
#include <string.h>

struct tally {
    size_t passed;
    size_t failed;
};

static unsigned hex_value(char digit)
{
    return digit <= '9' ? (unsigned)(digit - '0') : (unsigned)(digit - 'a' + 10);
}

static struct text decode_hex(struct arena *arena, struct text hex)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    for (size_t i = 0; i + 1 < hex.length && !text_is(hex, "-"); i += 2) {
        buffer_add_byte(&out, (char)(hex_value(hex.bytes[i]) * 16 + hex_value(hex.bytes[i + 1])));
    }
    return buffer_text(&out);
}

static void add_failure(struct buffer *out, const struct failure *failure)
{
    buffer_add_string(out, "ERROR ");
    buffer_add_string(out, failure->kind);
    buffer_add_string(out, ": ");
    for (size_t i = 0; i < failure->message.length; i++) {
        buffer_add_string(out, failure->message.bytes[i] == '\n' ? "\\n" : "");
        buffer_add(out, failure->message.bytes + i, failure->message.bytes[i] == '\n' ? 0 : 1);
    }
}

static struct text describe(struct arena *arena, struct text input, vector_parser *parse)
{
    struct failure failure;
    failure_clear(&failure);
    struct json_value *value = NULL;
    struct text canonical;
    struct buffer out;
    buffer_start(&out, arena);
    if (parse(arena, input, &value, &failure) && json_canonical_bytes(arena, value, &canonical, &failure)) {
        buffer_add_string(&out, "OK ");
        for (size_t i = 0; i < canonical.length; i++) {
            buffer_add_hex(&out, (unsigned char)canonical.bytes[i], 2);
        }
        return buffer_text(&out);
    }
    add_failure(&out, &failure);
    return buffer_text(&out);
}

static void check_line(struct arena *arena, struct text line, vector_parser *parse, struct tally *tally)
{
    const char *space = memchr(line.bytes, ' ', line.length);
    if (space == NULL) {
        return;
    }
    struct text hex = {line.bytes, (size_t)(space - line.bytes)};
    struct text expected = {space + 1, line.length - hex.length - 1};
    struct text got = describe(arena, decode_hex(arena, hex), parse);
    bool refused = text_is(expected, "UNSUPPORTED") && got.length > 26 && memcmp(got.bytes, "ERROR NotImplementedError:", 26) == 0;
    if (text_equal(got, expected) || refused) {
        tally->passed++;
        return;
    }
    tally->failed++;
    printf("FAIL %.*s\n  got      %.*s\n  expected %.*s\n", (int)hex.length, hex.bytes, (int)got.length, got.bytes,
           (int)expected.length, expected.bytes);
}

static void check_all(struct arena *arena, struct text vectors, vector_parser *parse, struct tally *tally)
{
    size_t start = 0;
    while (start < vectors.length) {
        const char *newline = memchr(vectors.bytes + start, '\n', vectors.length - start);
        size_t end = newline == NULL ? vectors.length : (size_t)(newline - vectors.bytes);
        struct text line = {vectors.bytes + start, end - start};
        check_line(arena, line, parse, tally);
        start = end + 1;
    }
}

static int run(struct arena *arena, const char *path, vector_parser *parse)
{
    struct failure failure;
    failure_clear(&failure);
    struct text vectors;
    if (!file_read(arena, path, &vectors, &failure)) {
        printf("%s: %s: %.*s\n", path, failure.kind, (int)failure.message.length, failure.message.bytes);
        return 1;
    }
    struct tally tally = {0, 0};
    check_all(arena, vectors, parse, &tally);
    printf("%s: %zu passed, %zu failed\n", path, tally.passed, tally.failed);
    return tally.failed == 0 && tally.passed > 0 ? 0 : 1;
}

int vectors_check(const char *directory, const char *file_name, vector_parser *parse)
{
    struct arena arena;
    arena_open(&arena);
    struct buffer path;
    buffer_start(&path, &arena);
    buffer_add_string(&path, directory);
    buffer_add_byte(&path, '/');
    buffer_add_string(&path, file_name);
    int status = run(&arena, path.bytes, parse);
    arena_close(&arena);
    return status;
}
