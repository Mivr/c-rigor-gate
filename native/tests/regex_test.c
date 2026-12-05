#include "buffer.h"
#include "regex.h"
#include "utf8.h"
#include "vectors.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { READ_BYTES = 65536, NOT_COMPILED_EXIT = 3, REPEATS = 1000 };

static struct text field(struct text *rest)
{
    const char *zero = memchr(rest->bytes, '\0', rest->length);
    size_t length = zero == NULL ? rest->length : (size_t)(zero - rest->bytes);
    struct text value = {rest->bytes, length};
    size_t skip = zero == NULL ? length : length + 1;
    rest->bytes += skip;
    rest->length -= skip;
    return value;
}

static struct json_value *position(struct arena *arena, struct text input, size_t offset)
{
    return json_integer(arena, (long long)utf8_count_code_points(input, offset));
}

static struct json_value *group_spans(struct arena *arena, const struct regex *regex, const struct regex_found *found)
{
    struct json_value *spans = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < regex->group_count; i++) {
        if (regex->group_names[i] == NULL) {
            continue;
        }
        struct json_value *span = json_new(arena, found->starts[i] == SIZE_MAX ? JSON_NULL : JSON_ARRAY);
        if (found->starts[i] != SIZE_MAX) {
            json_append(arena, span, position(arena, found->input, found->starts[i]));
            json_append(arena, span, position(arena, found->input, found->ends[i]));
        }
        json_append(arena, spans, span);
    }
    return spans;
}

static struct json_value *search_all(struct arena *arena, const struct regex *regex, struct text input)
{
    struct json_value *matches = json_new(arena, JSON_ARRAY);
    struct regex_found found = {input, 0, 0, NULL, NULL};
    while (found.end <= input.length && regex_search(arena, regex, input, &found)) {
        struct json_value *match = json_new(arena, JSON_ARRAY);
        json_append(arena, match, position(arena, input, found.start));
        json_append(arena, match, position(arena, input, found.end));
        json_append(arena, match, group_spans(arena, regex, &found));
        json_append(arena, matches, match);
        regex_pass_empty_match(&found);
    }
    return matches;
}

static bool judge_vector(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    struct text rest = input;
    struct text mode = field(&rest);
    struct text pattern = field(&rest);
    struct regex regex;
    if (!regex_compile(arena, arena_copy(arena, pattern.bytes, pattern.length), &regex)) {
        return failure_raise(failure, "error", text_of("the pattern does not compile"));
    }
    if (text_is(mode, "search")) {
        *result = search_all(arena, &regex, rest);
        return true;
    }
    bool matched = text_is(mode, "full") ? regex_fullmatch(&regex, rest) : regex_match(&regex, rest);
    *result = json_boolean(arena, matched);
    return true;
}

static struct text standard_input(struct arena *arena)
{
    struct buffer bytes;
    buffer_start(&bytes, arena);
    size_t count = 0;
    do {
        count = fread(buffer_reserve(&bytes, READ_BYTES), 1, READ_BYTES, stdin);
        buffer_commit(&bytes, count);
    } while (count == READ_BYTES);
    return buffer_text(&bytes);
}

static int search_once(const char *pattern)
{
    struct arena arena;
    arena_open(&arena);
    struct regex regex;
    struct regex_found found = {standard_input(&arena), 0, 0, NULL, NULL};
    bool compiled = regex_compile(&arena, pattern, &regex);
    bool matched = compiled && regex_search(&arena, &regex, found.input, &found);
    if (matched) {
        printf("%zu %zu\n", found.start, found.end);
    }
    arena_close(&arena);
    if (!compiled) {
        return NOT_COMPILED_EXIT;
    }
    return matched ? 0 : 1;
}

static int repeat_matches(const char *pattern)
{
    struct arena arena;
    arena_open(&arena);
    struct regex regex;
    struct text input = standard_input(&arena);
    bool compiled = regex_compile(&arena, pattern, &regex);
    const struct arena_block *before = arena.newest;
    size_t matched = 0;
    for (size_t round = 0; compiled && round < REPEATS; round++) {
        matched += regex_fullmatch(&regex, input) ? 1 : 0;
    }
    bool steady = arena.newest == before;
    printf("%zu %s\n", matched, steady ? "steady" : "the arena grew");
    arena_close(&arena);
    if (!compiled) {
        return NOT_COMPILED_EXIT;
    }
    return steady ? 0 : 1;
}

int main(int argument_count, char **arguments)
{
    if (argument_count == 3 && strcmp(arguments[1], "search") == 0) {
        return search_once(arguments[2]);
    }
    if (argument_count == 3 && strcmp(arguments[1], "repeat") == 0) {
        return repeat_matches(arguments[2]);
    }
    return vectors_check(argument_count > 1 ? arguments[1] : "tests", "regex_vectors.txt", judge_vector);
}
