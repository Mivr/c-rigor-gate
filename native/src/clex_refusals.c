#include "clex.h"

#include <string.h>

static const char marker_why[] = "a GNU line marker: only the compiler writes one";
static const char directive_why[] = "a directive after Unicode white space or a universal character name: the compile honours it, clang -E does not";
static const char variant_why[] = "an #import or #include_next: the decoupling scan reads only #include, so the edge it makes would not be judged";
static const char parent_why[] = "a .. path segment in a directive: the file it names depends on the directories around the product";

struct line_checker {
    struct arena *arena;
    struct clex_refusals *found;
    size_t capacity;
    uint32_t *line;
    size_t length;
    size_t start;
};

static void add_refusal(struct line_checker *checker, const char *rule, const char *why)
{
    struct clex_refusals *found = checker->found;
    if (found->count == checker->capacity) {
        size_t capacity = checker->capacity * 2 + 8;
        struct clex_refusal *items = arena_allocate(checker->arena, capacity * sizeof *items);
        if (found->count > 0) {
            memcpy(items, found->items, found->count * sizeof *items);
        }
        found->items = items;
        checker->capacity = capacity;
    }
    struct clex_refusal refusal = {checker->start, rule, why};
    found->items[found->count++] = refusal;
}

static bool plain_blanks(const uint32_t *points, size_t from, size_t stop)
{
    for (size_t i = from; i < stop; i++) {
        if (points[i] != ' ' && points[i] != '\t' && points[i] != '\f' && points[i] != '\v') {
            return false;
        }
    }
    return true;
}

static bool is_word(const uint32_t *points, size_t from, size_t stop, const char *word)
{
    size_t length = strlen(word);
    if (stop - from != length) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        if (points[from + i] != (uint32_t)(unsigned char)word[i]) {
            return false;
        }
    }
    return true;
}

static bool is_include_variant(const uint32_t *points, size_t name, size_t name_end)
{
    return is_word(points, name, name_end, "import") || is_word(points, name, name_end, "include_next");
}

static bool is_path_point(uint32_t point)
{
    return clex_is_name(point) || point == '-' || point == '.';
}

static bool is_parent_at(const uint32_t *points, size_t count, size_t place, size_t start)
{
    uint32_t before = place > start ? points[place - 1] : ' ';
    uint32_t after = place + 2 < count ? points[place + 2] : ' ';
    bool alone = !is_path_point(before) && !is_path_point(after);
    return alone && (before == '/' || after == '/');
}

static bool has_parent_segment(const uint32_t *points, size_t count, size_t start)
{
    for (size_t i = start; i + 1 < count; i++) {
        if (points[i] == '.' && points[i + 1] == '.' && is_parent_at(points, count, i, start)) {
            return true;
        }
    }
    return false;
}

static size_t name_end_of(const uint32_t *points, size_t count, size_t name)
{
    size_t name_end = name;
    while (name_end < count && clex_is_name(points[name_end])) {
        name_end++;
    }
    return name_end;
}

static void include_checks(struct line_checker *checker, size_t name, size_t name_end)
{
    if (is_include_variant(checker->line, name, name_end)) {
        add_refusal(checker, "include-variant", variant_why);
    }
    if (has_parent_segment(checker->line, checker->length, name)) {
        add_refusal(checker, "parent-segment", parent_why);
    }
}

static void check_line(struct line_checker *checker)
{
    const uint32_t *points = checker->line;
    size_t count = checker->length;
    size_t before = clex_space_end(points, count, 0);
    size_t after_hash = clex_hash_end(points, count, before);
    if (after_hash == 0) {
        return;
    }
    size_t name = clex_space_end(points, count, after_hash);
    if (name < count && points[name] >= '0' && points[name] <= '9') {
        add_refusal(checker, "line-marker", marker_why);
    }
    size_t name_end = name_end_of(points, count, name);
    size_t end = clex_space_end(points, count, name_end);
    bool plain = plain_blanks(points, 0, before) && plain_blanks(points, after_hash, name) && plain_blanks(points, name_end, end);
    if (!plain) {
        add_refusal(checker, "unicode-directive", directive_why);
    }
    include_checks(checker, name, name_end);
}

static void add_points(struct line_checker *checker, const struct clex_piece *piece)
{
    if (piece->kind == CLEX_COMMENT) {
        checker->line[checker->length++] = ' ';
        return;
    }
    memcpy(checker->line + checker->length, piece->points, piece->count * sizeof *piece->points);
    checker->length += piece->count;
}

static bool check_piece(struct line_checker *checker, const struct clex_piece *piece)
{
    checker->start = checker->start == 0 ? piece->line : checker->start;
    if (piece->kind == CLEX_OPEN) {
        checker->found->open = true;
        checker->found->open_line = piece->line;
        return false;
    }
    if (piece->kind != CLEX_NEWLINE) {
        add_points(checker, piece);
        return true;
    }
    check_line(checker);
    checker->length = 0;
    checker->start = 0;
    return true;
}

void clex_source_refusals(struct arena *arena, struct text bytes, struct clex_refusals *found)
{
    struct clex_nfa nfa;
    struct clex_reader reader;
    struct clex_piece piece;
    struct line_checker checker = {arena, found, 0, NULL, 0, 0};
    memset(found, 0, sizeof *found);
    clex_build(arena, &nfa);
    clex_open(&reader, arena, &nfa, bytes);
    checker.line = arena_allocate(arena, (reader.chars.count + 1) * sizeof *checker.line);
    while (clex_next(&reader, &piece)) {
        if (!check_piece(&checker, &piece)) {
            return;
        }
    }
    if (checker.length > 0) {
        check_line(&checker);
    }
}
