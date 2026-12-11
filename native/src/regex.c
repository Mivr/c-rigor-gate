#include "regex_node.h"

#include "pcre2.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(PCRE2_MAJOR == 10 && PCRE2_MINOR == 49, "pcre2.h is the header of the pinned release");

enum { MATCH_LIMIT = 10000000, DEPTH_LIMIT = 1000000, HEAP_LIMIT_KIBIBYTES = 524288, GIVEN_SLOTS = 16 };
enum { REGEX_FAILED_EXIT = 2, MESSAGE_BYTES = 256 };

struct regex_engine {
    pcre2_code *code;
    pcre2_code *on_empty;
    pcre2_match_context *limits;
};

struct regex_attempt {
    size_t start;
    uint32_t options;
    size_t *starts;
    size_t *ends;
    size_t whole_start;
    size_t whole_end;
};

bool regex_is_word(unsigned long code_point)
{
    if (code_point < 128) {
        bool letter = (code_point | 32) >= 'a' && (code_point | 32) <= 'z';
        return letter || code_point == '_' || (code_point >= '0' && code_point <= '9');
    }
    return code_point == '_' || unicode_is_alnum(code_point);
}

static void *arena_grab(size_t size, void *arena)
{
    return arena_allocate(arena, size);
}

static void arena_keeps(void *memory, void *arena)
{
    (void)memory;
    (void)arena;
}

static pcre2_code *compiled(pcre2_compile_context *context, const char *pattern, size_t group_count)
{
    int error = 0;
    PCRE2_SIZE offset = 0;
    uint32_t captures = 0;
    uint32_t options = PCRE2_UTF | PCRE2_UCP | PCRE2_MATCH_INVALID_UTF;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)(const void *)pattern, PCRE2_ZERO_TERMINATED, options, &error, &offset, context);
    bool same_groups = code != NULL && pcre2_pattern_info(code, PCRE2_INFO_CAPTURECOUNT, &captures) == 0 && captures == group_count;
    return same_groups ? code : NULL;
}

static pcre2_match_context *limits_of(pcre2_general_context *general)
{
    pcre2_match_context *limits = pcre2_match_context_create(general);
    bool set = limits != NULL && pcre2_set_match_limit(limits, MATCH_LIMIT) == 0 && pcre2_set_depth_limit(limits, DEPTH_LIMIT) == 0 &&
               pcre2_set_heap_limit(limits, HEAP_LIMIT_KIBIBYTES) == 0;
    return set ? limits : NULL;
}

static bool engine_of(struct arena *arena, const char *pattern, const struct regex_syntax *syntax, struct regex_engine *engine)
{
    pcre2_general_context *general = pcre2_general_context_create(arena_grab, arena_keeps, arena);
    pcre2_compile_context *context = general == NULL ? NULL : pcre2_compile_context_create(general);
    if (context == NULL) {
        return false;
    }
    engine->code = compiled(context, pattern, syntax->group_count);
    engine->on_empty = syntax->on_empty == pattern ? engine->code : compiled(context, syntax->on_empty, syntax->group_count);
    engine->limits = limits_of(general);
    return engine->code != NULL && engine->on_empty != NULL && engine->limits != NULL;
}

bool regex_compile(struct arena *arena, const char *pattern, struct regex *regex)
{
    struct regex_syntax syntax;
    struct regex_engine *engine = arena_allocate(arena, sizeof *engine);
    memset(engine, 0, sizeof *engine);
    bool checked = regex_check(arena, pattern, &syntax);
    *regex = (struct regex){arena_copy(arena, pattern, strlen(pattern)), syntax.group_count, syntax.group_names, engine};
    return checked && engine_of(arena, pattern, &syntax, engine);
}

static void stop(const struct regex *regex, int code)
{
    PCRE2_UCHAR message[MESSAGE_BYTES];
    if (pcre2_get_error_message(code, message, sizeof message) < 0) {
        message[0] = '\0';
    }
    fprintf(stderr, "rigor: internal error: RegexError: the pattern %s: %s\n", regex->pattern, (const char *)message);
    exit(REGEX_FAILED_EXIT);
}

static void keep_groups(const struct regex *regex, const PCRE2_SIZE *pairs, struct regex_attempt *attempt)
{
    attempt->whole_start = pairs[0];
    attempt->whole_end = pairs[1];
    for (size_t i = 0; attempt->starts != NULL && i < regex->group_count; i++) {
        attempt->starts[i] = pairs[2 * i + 2];
        attempt->ends[i] = pairs[2 * i + 3];
    }
}

static pcre2_match_data *data_for(const pcre2_code *code)
{
    pcre2_general_context *heap = pcre2_general_context_create(NULL, NULL, NULL);
    pcre2_match_data *data = heap == NULL ? NULL : pcre2_match_data_create_from_pattern(code, heap);
    pcre2_general_context_free(heap);
    if (data == NULL) {
        fputs("rigor: internal error: MemoryError: out of memory\n", stderr);
        exit(REGEX_FAILED_EXIT);
    }
    return data;
}

static bool attempt_match(const struct regex *regex, struct text input, struct regex_attempt *attempt)
{
    pcre2_code *code = input.length == 0 ? regex->engine->on_empty : regex->engine->code;
    pcre2_match_data *data = data_for(code);
    PCRE2_SPTR subject = (PCRE2_SPTR)(const void *)(input.bytes == NULL ? "" : input.bytes);
    int result = pcre2_match(code, subject, input.length, attempt->start, attempt->options, data, regex->engine->limits);
    if (result > 0) {
        keep_groups(regex, pcre2_get_ovector_pointer(data), attempt);
    }
    pcre2_match_data_free(data);
    if (result <= 0 && result != PCRE2_ERROR_NOMATCH) {
        stop(regex, result);
    }
    return result > 0;
}

bool regex_fullmatch(const struct regex *regex, struct text input)
{
    struct regex_attempt attempt = {0, PCRE2_ANCHORED | PCRE2_ENDANCHORED, NULL, NULL, 0, 0};
    return attempt_match(regex, input, &attempt);
}

bool regex_match(const struct regex *regex, struct text input)
{
    struct regex_attempt attempt = {0, PCRE2_ANCHORED, NULL, NULL, 0, 0};
    return attempt_match(regex, input, &attempt);
}

bool regex_matches(struct arena *arena, const char *pattern, struct text input)
{
    struct regex regex;
    return regex_compile(arena, pattern, &regex) && regex_fullmatch(&regex, input);
}

bool regex_search(struct arena *arena, const struct regex *regex, struct text input, struct regex_found *found)
{
    size_t slots = regex->group_count + 1;
    bool given = found->starts != NULL && slots <= GIVEN_SLOTS;
    size_t *starts = given ? found->starts : arena_allocate(arena, slots * sizeof(size_t));
    size_t *ends = given ? found->ends : arena_allocate(arena, slots * sizeof(size_t));
    struct regex_attempt attempt = {found->end, 0, starts, ends, 0, 0};
    if (found->end > input.length || !attempt_match(regex, input, &attempt)) {
        return false;
    }
    *found = (struct regex_found){input, attempt.whole_start, attempt.whole_end, starts, ends};
    return true;
}

void regex_pass_empty_match(struct regex_found *found)
{
    size_t length = 1;
    if (found->end == found->start && found->end < found->input.length) {
        utf8_decode(found->input, found->end, &length);
    }
    found->end += found->end == found->start ? length : 0;
}

bool regex_group(const struct regex *regex, const struct regex_found *found, const char *name, struct text *value)
{
    for (size_t i = 0; i < regex->group_count; i++) {
        const char *group_name = regex->group_names[i];
        if (group_name != NULL && strcmp(group_name, name) == 0 && found->starts[i] != SIZE_MAX) {
            *value = (struct text){found->input.bytes + found->starts[i], found->ends[i] - found->starts[i]};
            return true;
        }
    }
    return false;
}
