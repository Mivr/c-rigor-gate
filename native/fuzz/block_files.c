#define _POSIX_C_SOURCE 200809L

#include "growth.h"

#include "buffer.h"
#include "file_io.h"

#include <stdio.h>
#include <string.h>

enum { address_bytes = 32 };

static struct text next_line(struct text text, size_t *cursor)
{
    size_t start = *cursor < text.length ? *cursor : text.length;
    const char *end = memchr(text.bytes + start, '\n', text.length - start);
    size_t stop = end != NULL ? (size_t)(end - text.bytes) : text.length;
    *cursor = stop + 1;
    return (struct text){text.bytes + start, stop - start};
}

static struct text file_of(struct text location)
{
    size_t colons = 0;
    size_t end = location.length;
    while (end > 0 && colons < 2) {
        end--;
        colons += location.bytes[end] == ':';
    }
    struct text file = colons == 2 ? (struct text){location.bytes, end} : location;
    if (file.length > 2 && memcmp(file.bytes, "./", 2) == 0) {
        file = (struct text){file.bytes + 2, file.length - 2};
    }
    return file;
}

static bool ends_with(struct text file, const char *own)
{
    size_t length = strlen(own);
    if (file.length < length || memcmp(file.bytes + file.length - length, own, length) != 0) {
        return false;
    }
    return file.length == length || file.bytes[file.length - length - 1] == '/';
}

static bool counted_file(struct text file, const char *const *own_files)
{
    if (file.length == 0 || file.bytes[0] == '?') {
        return false;
    }
    for (size_t i = 0; own_files[i] != NULL; i++) {
        if (ends_with(file, own_files[i])) {
            return false;
        }
    }
    return true;
}

static struct text block_queries(const struct fuzz_setup *setup, const struct fuzz_blocks *blocks)
{
    struct buffer queries;
    buffer_start(&queries, setup->arena);
    for (size_t i = 0; i < blocks->count; i++) {
        buffer_add_string(&queries, "CODE \"");
        buffer_add_string(&queries, setup->binary_real);
        char address[address_bytes];
        snprintf(address, sizeof address, "\" 0x%lx", blocks->addresses[i]);
        buffer_add_string(&queries, address);
        buffer_add_byte(&queries, '\n');
    }
    return buffer_text(&queries);
}

static bool answers_of(const struct fuzz_setup *setup, const struct fuzz_blocks *blocks, struct text *answers)
{
    const char *query_path = fuzz_path(setup->arena, setup->work, "block_queries.txt");
    const char *answer_path = fuzz_path(setup->arena, setup->work, "block_answers.txt");
    return fuzz_write(query_path, block_queries(setup, blocks)) && fuzz_symbolizer_run(setup, query_path, answer_path) &&
           file_try_read(setup->arena, answer_path, answers) == 0;
}

static struct text first_file(struct text answers, size_t *cursor)
{
    next_line(answers, cursor);
    struct text file = file_of(next_line(answers, cursor));
    while (*cursor < answers.length && next_line(answers, cursor).length > 0) {
        continue;
    }
    return file;
}

bool fuzz_blocks_keep(const struct fuzz_setup *setup, const char *const *own_files, struct fuzz_blocks *blocks)
{
    struct text answers;
    if (!answers_of(setup, blocks, &answers)) {
        return false;
    }
    size_t cursor = 0;
    size_t kept = 0;
    blocks->files = arena_allocate(setup->arena, (blocks->count + 1) * sizeof *blocks->files);
    for (size_t i = 0; i < blocks->count; i++) {
        struct text file = first_file(answers, &cursor);
        if (counted_file(file, own_files)) {
            blocks->files[kept] = arena_copy(setup->arena, file.bytes, file.length);
            blocks->addresses[kept++] = blocks->addresses[i];
        }
    }
    blocks->count = kept;
    return true;
}
