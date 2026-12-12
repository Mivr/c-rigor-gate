#include "sim_hashes.h"

#include "buffer.h"
#include "pynumeral.h"
#include "pyrepr.h"
#include "pytext.h"
#include "text_set.h"

#include <stdlib.h>
#include <string.h>

enum { FIRST_CAPACITY = 64 };

static bool refuse_line(struct arena *arena, struct text line, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "bad hashes line: ");
    pyrepr_text(&message, line);
    return failure_raise(failure, "ValueError", buffer_text(&message));
}

static bool refuse_shared(struct arena *arena, struct text index, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "seed index ");
    buffer_add_text(&message, index);
    buffer_add_string(&message, " is in two shards");
    return failure_raise(failure, "ValueError", buffer_text(&message));
}

static bool split_line(struct text line, struct sim_hash_row *row)
{
    struct text *parts[] = {&row->index, &row->seed, &row->trace, &row->state};
    size_t part = 0;
    size_t start = 0;
    for (size_t i = 0; i <= line.length; i++) {
        if (i < line.length && line.bytes[i] != ' ') {
            continue;
        }
        if (part == sizeof parts / sizeof parts[0]) {
            return false;
        }
        *parts[part++] = (struct text){line.bytes + start, i - start};
        start = i + 1;
    }
    return part == sizeof parts / sizeof parts[0];
}

static int compare_indices(struct text left, struct text right)
{
    if (left.length != right.length) {
        return left.length < right.length ? -1 : 1;
    }
    return left.length == 0 ? 0 : memcmp(left.bytes, right.bytes, left.length);
}

static int compare_rows(const void *left, const void *right)
{
    const struct sim_hash_row *first = left;
    const struct sim_hash_row *second = right;
    int order = compare_indices(first->index, second->index);
    return order != 0 ? order : (first->order > second->order) - (first->order < second->order);
}

static void add_row(struct arena *arena, struct sim_hashes *hashes, struct sim_hash_row row)
{
    if (hashes->count == hashes->capacity) {
        size_t capacity = hashes->capacity == 0 ? FIRST_CAPACITY : hashes->capacity * 2;
        struct sim_hash_row *rows = arena_allocate(arena, capacity * sizeof *rows);
        if (hashes->count > 0) {
            memcpy(rows, hashes->rows, hashes->count * sizeof *rows);
        }
        hashes->rows = rows;
        hashes->capacity = capacity;
    }
    row.order = hashes->count;
    hashes->rows[hashes->count++] = row;
}

static bool read_row(struct arena *arena, struct text line, struct sim_hash_row *row, struct failure *failure)
{
    if (!split_line(line, row) || !pynumeral_is_digits(row->index)) {
        return refuse_line(arena, line, failure);
    }
    struct pyaccess access = {arena, failure};
    return pynumeral_integer(access, row->index, &row->index);
}

static size_t first_repeated_row(struct arena *arena, const struct sim_hashes *hashes, size_t start)
{
    size_t count = hashes->count - start;
    struct text *indices = arena_allocate(arena, (count + 1) * sizeof *indices);
    for (size_t i = 0; i < count; i++) {
        indices[i] = hashes->rows[start + i].index;
    }
    return start + text_first_repeat(arena, indices, count);
}

bool sim_hashes_parse(struct arena *arena, struct text input, struct sim_hashes *hashes, struct failure *failure)
{
    size_t start = hashes->count;
    struct list lines = pytext_splitlines(arena, input);
    struct failure problem;
    failure_clear(&problem);
    for (size_t i = 0; i < lines.count && !problem.raised; i++) {
        struct sim_hash_row row;
        if (read_row(arena, list_text(&lines, i), &row, &problem)) {
            add_row(arena, hashes, row);
        }
    }
    size_t repeated = first_repeated_row(arena, hashes, start);
    if (repeated < hashes->count) {
        return refuse_line(arena, list_text(&lines, repeated - start), failure);
    }
    repeated = first_repeated_row(arena, hashes, 0);
    if (repeated < hashes->count) {
        return refuse_shared(arena, hashes->rows[repeated].index, failure);
    }
    return !problem.raised || failure_raise(failure, problem.kind, problem.message);
}

void sim_hashes_settle(struct sim_hashes *hashes)
{
    if (hashes->count == 0) {
        return;
    }
    qsort(hashes->rows, hashes->count, sizeof *hashes->rows, compare_rows);
    size_t kept = 0;
    for (size_t i = 0; i < hashes->count; i++) {
        bool replaced = i + 1 < hashes->count && compare_indices(hashes->rows[i].index, hashes->rows[i + 1].index) == 0;
        if (!replaced) {
            hashes->rows[kept++] = hashes->rows[i];
        }
    }
    hashes->count = kept;
}

size_t sim_hashes_distinct_traces(struct arena *arena, const struct sim_hashes *hashes)
{
    struct text *traces = arena_allocate(arena, (hashes->count + 1) * sizeof *traces);
    for (size_t i = 0; i < hashes->count; i++) {
        traces[i] = hashes->rows[i].trace;
    }
    struct text_set distinct;
    text_set_build(arena, traces, hashes->count, &distinct);
    return distinct.count;
}

const struct sim_hash_row *sim_hashes_find(const struct sim_hashes *hashes, struct text index)
{
    for (size_t i = 0; i < hashes->count; i++) {
        if (text_equal(hashes->rows[i].index, index)) {
            return &hashes->rows[i];
        }
    }
    return NULL;
}

struct text sim_hashes_text(struct arena *arena, const struct sim_hashes *hashes)
{
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < hashes->count; i++) {
        const struct sim_hash_row *row = &hashes->rows[i];
        const struct text parts[] = {row->index, row->seed, row->trace, row->state};
        for (size_t part = 0; part < sizeof parts / sizeof parts[0]; part++) {
            buffer_add_string(&out, part > 0 ? " " : "");
            buffer_add_text(&out, parts[part]);
        }
        buffer_add_byte(&out, '\n');
    }
    return buffer_text(&out);
}
