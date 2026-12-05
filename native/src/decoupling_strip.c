#include "decoupling_strip.h"

#include <string.h>

static struct text without_nul(struct arena *arena, struct text source)
{
    if (source.length == 0 || memchr(source.bytes, '\0', source.length) == NULL) {
        return source;
    }
    char *copy = arena_copy(arena, source.bytes, source.length);
    for (size_t i = 0; i < source.length; i++) {
        copy[i] = copy[i] == '\0' ? ' ' : copy[i];
    }
    return (struct text){copy, source.length};
}

static void add_new_lines(struct stripped *out, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        out->points[out->count++] = '\n';
    }
    out->line += count;
}

static void add_comment(struct stripped *out, const struct clex_piece *piece)
{
    size_t lines = 0;
    for (size_t i = 0; i < piece->count; i++) {
        lines += piece->points[i] == '\n' ? 1 : 0;
    }
    out->points[out->count++] = ' ';
    add_new_lines(out, lines);
}

static void add_piece(struct stripped *out, const struct clex_piece *piece, bool literals)
{
    if (piece->kind == CLEX_NEWLINE) {
        add_new_lines(out, piece->line + 1 - out->line);
    } else if (piece->kind == CLEX_COMMENT || piece->kind == CLEX_OPEN) {
        add_comment(out, piece);
    } else if (piece->kind == CLEX_LITERAL && !literals) {
        out->points[out->count++] = piece->points[0];
        out->points[out->count++] = piece->points[0];
    } else if (piece->kind != CLEX_RAW || literals) {
        memcpy(out->points + out->count, piece->points, piece->count * sizeof *piece->points);
        out->count += piece->count;
    }
}

struct stripped decoupling_strip(struct arena *arena, const struct clex_nfa *nfa, struct text source, bool literals)
{
    struct clex_reader reader;
    struct clex_piece piece;
    clex_open(&reader, arena, nfa, without_nul(arena, source));
    size_t lines = reader.chars.count == 0 ? 0 : reader.chars.lines[reader.chars.count - 1];
    struct stripped out = {arena_allocate(arena, (2 * reader.chars.count + lines + 1) * sizeof *out.points), 0, 1};
    while (clex_next(&reader, &piece)) {
        add_piece(&out, &piece, literals);
    }
    return out;
}

bool stripped_next_line(const struct stripped *text, struct stripped_line *line)
{
    const uint32_t *end = text->points + text->count;
    if (line->points != NULL && line->points + line->count == end) {
        return false;
    }
    line->points = line->points == NULL ? text->points : line->points + line->count + 1;
    line->count = 0;
    line->number++;
    while (line->points + line->count < end && line->points[line->count] != '\n') {
        line->count++;
    }
    return true;
}

size_t stripped_directive(const struct stripped_line *line)
{
    size_t hash = clex_hash_end(line->points, line->count, clex_space_end(line->points, line->count, 0));
    return hash == 0 ? 0 : clex_space_end(line->points, line->count, hash);
}
