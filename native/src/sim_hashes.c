#include "sim.h"

#include "buffer.h"
#include "pynumeral.h"
#include "pysplit.h"
#include "pyrepr.h"
#include "results_dir.h"
#include "sha256.h"

#include <stdlib.h>
#include <string.h>

enum { HASH_PARTS = 4 };

struct hash_lines {
    struct buffer rows;
    struct buffer lines;
    size_t count;
    bool bad;
};

static bool split_parts(struct text line, struct text *parts)
{
    size_t found = 0;
    size_t start = 0;
    for (size_t i = 0; i <= line.length; i++) {
        if (i < line.length && line.bytes[i] != ' ') {
            continue;
        }
        if (found == HASH_PARTS) {
            return false;
        }
        parts[found++] = (struct text){line.bytes + start, i - start};
        start = i + 1;
    }
    return found == HASH_PARTS;
}

static bool bad_line(struct judge_context *context, const char *path, struct text line)
{
    struct buffer shown;
    buffer_start(&shown, context->arena);
    pyrepr_text(&shown, line);
    return sim_fail(context, sim_word(path), (struct sim_words){"bad hashes line ", buffer_text(&shown), ""});
}

static bool hashes_are_hex(const struct text *parts)
{
    for (size_t i = 1; i < HASH_PARTS; i++) {
        if (!sim_hex_digits(parts[i], SIM_SEED_DIGITS)) {
            return false;
        }
    }
    return true;
}

static bool ascii_digits(struct text word)
{
    for (size_t i = 0; i < word.length; i++) {
        if (word.bytes[i] < '0' || word.bytes[i] > '9') {
            return false;
        }
    }
    return word.length > 0;
}

static bool read_line(struct judge_context *context, struct text line, struct sim_row *row, bool *bad)
{
    struct text parts[HASH_PARTS];
    *bad = !split_parts(line, parts) || !ascii_digits(parts[0]);
    if (*bad || !pynumeral_integer(judge_access(context), parts[0], &row->index)) {
        return false;
    }
    row->seed = parts[1];
    row->trace = parts[2];
    row->state = parts[3];
    *bad = !hashes_are_hex(parts);
    return !*bad;
}

static size_t first_repeat(struct arena *arena, const struct hash_lines *found)
{
    const struct sim_row *rows = (const struct sim_row *)(const void *)found->rows.bytes;
    struct text *indexes = arena_allocate(arena, (found->count + 1) * sizeof *indexes);
    for (size_t i = 0; i < found->count; i++) {
        indexes[i] = rows[i].index;
    }
    return text_first_repeat(arena, indexes, found->count);
}

static void read_until_bad(struct judge_context *context, struct text text, struct hash_lines *found)
{
    struct text line;
    bool valid = true;
    while (valid && pysplit_next_line(&text, &line)) {
        struct sim_row *row = (struct sim_row *)(void *)buffer_reserve(&found->rows, sizeof *row);
        buffer_add(&found->lines, (const char *)&line, sizeof line);
        valid = read_line(context, line, row, &found->bad);
        if (valid) {
            buffer_commit(&found->rows, sizeof *row);
            found->count++;
        }
    }
}

static bool read_lines(struct judge_context *context, const char *path, struct text text, struct hash_lines *found)
{
    struct failure *outer = context->failure;
    struct failure later;
    failure_clear(&later);
    context->failure = &later;
    read_until_bad(context, text, found);
    context->failure = outer;
    size_t repeat = first_repeat(context->arena, found);
    if (repeat < found->count || found->bad) {
        return bad_line(context, path, ((const struct text *)(const void *)found->lines.bytes)[repeat]);
    }
    return !later.raised || failure_raise(outer, later.kind, later.message);
}

static int compare_rows(const void *left, const void *right)
{
    return text_compare((*(const struct sim_row *const *)left)->index, (*(const struct sim_row *const *)right)->index);
}

static void sort_rows(struct arena *arena, struct sim_rows *rows)
{
    rows->sorted = arena_allocate(arena, (rows->count + 1) * sizeof *rows->sorted);
    for (size_t i = 0; i < rows->count; i++) {
        rows->sorted[i] = &rows->items[i];
    }
    qsort(rows->sorted, rows->count, sizeof *rows->sorted, compare_rows);
}

static int compare_index(const void *key, const void *item)
{
    return text_compare(*(const struct text *)key, (*(const struct sim_row *const *)item)->index);
}

const struct sim_row *sim_row_find(const struct sim_rows *rows, struct text index)
{
    const struct sim_row *const *found =
        rows->count == 0 ? NULL : bsearch(&index, rows->sorted, rows->count, sizeof *rows->sorted, compare_index);
    return found == NULL ? NULL : *found;
}

bool sim_load_hashes(struct sim_run *run, const char *path, struct sim_rows *rows)
{
    struct judge_context *context = run->context;
    struct hash_lines found;
    struct text text;
    buffer_start(&found.rows, context->arena);
    buffer_start(&found.lines, context->arena);
    found.count = 0;
    found.bad = false;
    if (!results_text(context, path, &text) || !read_lines(context, path, text, &found)) {
        return false;
    }
    if (text.length > 0 && text.bytes[text.length - 1] != '\n') {
        return sim_fail(context, sim_word(path), sim_word("the last line is not terminated"));
    }
    rows->items = (const struct sim_row *)(const void *)found.rows.bytes;
    rows->count = found.count;
    rows->sha = sha256_text(context->arena, text);
    sort_rows(context->arena, rows);
    return true;
}
