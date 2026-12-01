#include "suppressions.h"

#include "layout_text.h"
#include "pyrepr.h"
#include "repo_path.h"

#include <stdlib.h>
#include <string.h>

struct added_line {
    const struct json_value *number;
    struct text line;
    size_t index;
};

struct keyed_line {
    const struct json_value *number;
    size_t index;
};

struct added_scan {
    struct suppressions *state;
    const struct git_change *change;
    struct text shown;
    struct text path;
    struct added_line *lines;
    size_t count;
    struct added_line *by_number;
    size_t numbered;
    bool head_loaded;
    struct text *head;
    size_t head_count;
};

static bool refuse_number(struct suppressions *state, const struct json_value *number)
{
    struct buffer message;
    buffer_start(&message, state->context->arena);
    bool unhashable = number->kind == JSON_ARRAY || number->kind == JSON_OBJECT;
    buffer_add_string(&message, unhashable ? "unhashable type: '" : "unsupported operand type(s) for -: '");
    buffer_add_string(&message, json_type_name(number));
    buffer_add_string(&message, unhashable ? "'" : "' and 'int'");
    bool numeric = number->kind == JSON_INTEGER || number->kind == JSON_FLOAT || number->kind == JSON_TRUE ||
                   number->kind == JSON_FALSE;
    if (numeric) {
        return judge_internal_error(state->context, text_of("suppressions: a line number is a small integer"));
    }
    return failure_raise(state->context->failure, "TypeError", buffer_text(&message));
}

static bool hashable_numbers(struct suppressions *state, const struct git_change *change)
{
    for (size_t i = 0; i < change->added_count; i++) {
        enum json_kind kind = change->added[i].number->kind;
        if (kind == JSON_ARRAY || kind == JSON_OBJECT) {
            return refuse_number(state, change->added[i].number);
        }
    }
    return true;
}

static bool small_integer(const struct json_value *number)
{
    return number->kind == JSON_INTEGER && number->digits.length == 0;
}

static int key_rank(const struct json_value *number)
{
    if (small_integer(number)) {
        return 0;
    }
    return number->kind == JSON_STRING ? 1 : number->kind == JSON_NULL ? 2 : 3;
}

static int compare_values(const struct keyed_line *first, const struct keyed_line *second)
{
    int rank = key_rank(first->number);
    if (rank != key_rank(second->number)) {
        return rank < key_rank(second->number) ? -1 : 1;
    }
    if (rank == 0) {
        long long left = first->number->integer;
        long long right = second->number->integer;
        return left < right ? -1 : left > right;
    }
    if (rank == 1) {
        return text_compare(first->number->string, second->number->string);
    }
    return rank == 2 ? 0 : first->index < second->index ? -1 : first->index > second->index;
}

static int compare_keyed(const void *left, const void *right)
{
    const struct keyed_line *first = left;
    const struct keyed_line *second = right;
    int order = compare_values(first, second);
    return order != 0 ? order : first->index < second->index ? -1 : first->index > second->index;
}

static int compare_positions(const void *left, const void *right)
{
    const struct added_line *first = left;
    const struct added_line *second = right;
    return first->index < second->index ? -1 : first->index > second->index;
}

static struct keyed_line *sorted_keys(struct arena *arena, const struct git_change *change)
{
    struct keyed_line *keyed = arena_allocate(arena, (change->added_count + 1) * sizeof *keyed);
    for (size_t i = 0; i < change->added_count; i++) {
        keyed[i] = (struct keyed_line){change->added[i].number, i};
    }
    if (change->added_count > 0) {
        qsort(keyed, change->added_count, sizeof *keyed, compare_keyed);
    }
    return keyed;
}

static void index_numbers(struct added_scan *scan)
{
    struct arena *arena = scan->state->context->arena;
    scan->by_number = arena_allocate(arena, (scan->count + 1) * sizeof *scan->by_number);
    scan->numbered = 0;
    for (size_t i = 0; i < scan->count; i++) {
        if (small_integer(scan->lines[i].number)) {
            scan->by_number[scan->numbered++] = scan->lines[i];
        }
    }
    if (scan->count > 0) {
        qsort(scan->lines, scan->count, sizeof *scan->lines, compare_positions);
    }
}

static void collect_lines(struct added_scan *scan)
{
    struct arena *arena = scan->state->context->arena;
    size_t total = scan->change->added_count;
    struct keyed_line *keyed = sorted_keys(arena, scan->change);
    scan->lines = arena_allocate(arena, (total + 1) * sizeof *scan->lines);
    scan->count = 0;
    for (size_t i = 0; i < total; i++) {
        size_t last = i;
        while (last + 1 < total && compare_values(&keyed[i], &keyed[last + 1]) == 0) {
            last++;
        }
        struct text line = patterns_latin1(arena, scan->change->added[keyed[last].index].line);
        scan->lines[scan->count++] = (struct added_line){keyed[i].number, line, keyed[i].index};
        i = last;
    }
    index_numbers(scan);
}

static int compare_to_successor(const void *key, const void *item)
{
    long long below = *(const long long *)key;
    long long number = ((const struct added_line *)item)->number->integer;
    return number >= below ? -1 : number + 1 < below;
}

static bool load_head(struct added_scan *scan)
{
    struct suppressions *state = scan->state;
    struct text bytes = {"", 0};
    scan->head_loaded = true;
    if (!json_is_string(scan->change->new_mode, "160000") &&
        !gitfacts_blob(judge_access(state->context), &state->facts, scan->change->new_blob, &bytes)) {
        return false;
    }
    scan->head = arena_allocate(state->context->arena, (bytes.length + 2) * sizeof *scan->head);
    scan->head_count = 0;
    size_t start = 0;
    for (size_t i = 0; i <= bytes.length; i++) {
        if (i == bytes.length || bytes.bytes[i] == '\n') {
            scan->head[scan->head_count++] = (struct text){bytes.bytes + start, i - start};
            start = i + 1;
        }
    }
    return true;
}

static bool line_above(struct added_scan *scan, long long below, struct text *above)
{
    const struct added_line *found =
        scan->numbered == 0 ? NULL : bsearch(&below, scan->by_number, scan->numbered, sizeof *scan->by_number, compare_to_successor);
    if (found != NULL) {
        *above = found->line;
        return true;
    }
    if (!scan->head_loaded && !load_head(scan)) {
        return false;
    }
    bool inside = below >= 2 && (unsigned long long)below - 1 <= scan->head_count;
    *above = inside ? patterns_latin1(scan->state->context->arena, scan->head[below - 2]) : text_of("");
    return true;
}

static bool any_secret(const struct suppressions *state)
{
    for (size_t i = 0; i < state->patterns.count; i++) {
        if (state->hits[i] && patterns_is_secret(i)) {
            return true;
        }
    }
    return false;
}

static bool scan_line(struct added_scan *scan, const struct added_line *added)
{
    struct suppressions *state = scan->state;
    long long number = added->number->integer;
    struct pattern_line line = {scan->path, added->line, text_of("")};
    patterns_matching(state->context->arena, &state->patterns, &line, state->hits);
    if (any_secret(state)) {
        if (!line_above(scan, number, &line.above)) {
            return false;
        }
        patterns_matching(state->context->arena, &state->patterns, &line, state->hits);
    }
    for (size_t i = 0; i < state->patterns.count; i++) {
        struct violation violation = {scan->shown, number, i};
        if (state->hits[i] && !suppressions_violation(state, &violation, "forbidden-pattern")) {
            return false;
        }
    }
    return true;
}

static bool scan_added(struct suppressions *state, const struct git_change *change, struct text shown)
{
    struct added_scan scan = {state, change, shown, layout_escaped(state->context->arena, change->path), NULL, 0, NULL, 0, false,
                              NULL, 0};
    if (!hashable_numbers(state, change)) {
        return false;
    }
    collect_lines(&scan);
    for (size_t i = 0; i < scan.count; i++) {
        if (!small_integer(scan.lines[i].number)) {
            return refuse_number(state, scan.lines[i].number);
        }
        if (!scan_line(&scan, &scan.lines[i])) {
            return false;
        }
    }
    return true;
}

static bool raise_patch_error(struct suppressions *state, const struct json_value *error)
{
    struct buffer message;
    buffer_start(&message, state->context->arena);
    pystr_value(&message, error);
    return judge_internal_error(state->context, buffer_text(&message));
}

bool suppressions_change(struct suppressions *state, const struct git_change *change)
{
    if (json_is_string(change->status, "D")) {
        return true;
    }
    struct arena *arena = state->context->arena;
    struct text shown = repo_path_display(arena, change->path);
    if (patterns_is_binary_name(layout_escaped(arena, change->path))) {
        struct json_value *finding = judge_finding(state->context, "binary-artifact", SEVERITY_ERROR);
        json_put_literal(arena, finding, "path", json_string(arena, shown));
    }
    if (change->patch_error->kind != JSON_NULL) {
        return raise_patch_error(state, change->patch_error);
    }
    return scan_added(state, change, shown);
}
