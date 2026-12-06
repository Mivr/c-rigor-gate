#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include "buffer.h"
#include "file_io.h"

#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

struct raw_line {
    struct text whole;
    bool frame;
    bool summary;
    struct text head;
    struct text number;
    struct text address;
    struct text module;
    struct text offset;
    struct text rest;
};

struct answer_pair {
    struct text function;
    struct text location;
};

struct answers {
    struct answer_pair *pairs;
    size_t *first;
    size_t *count;
    size_t pair_count;
};

struct rendering {
    struct buffer *out;
    struct text prefix;
    size_t counter;
};

static struct text slice(struct text whole, size_t start, size_t end)
{
    return (struct text){whole.bytes + start, end - start};
}

static size_t skip_hex(struct text line, size_t position)
{
    while (position < line.length && strchr("0123456789abcdefABCDEF", line.bytes[position]) != NULL && line.bytes[position] != '\0') {
        position++;
    }
    return position;
}

static bool location_at(struct text line, size_t open, struct raw_line *parsed)
{
    const char *close = open < line.length && line.bytes[open] == '(' ? memchr(line.bytes + open, ')', line.length - open) : NULL;
    if (close == NULL) {
        return false;
    }
    size_t end = (size_t)(close - line.bytes);
    size_t plus = end;
    while (plus > open + 1 && !(line.bytes[plus - 1] == '+' && end - plus > 2 && line.bytes[plus] == '0' && line.bytes[plus + 1] == 'x')) {
        plus--;
    }
    parsed->module = slice(line, open + 1, plus - 1);
    parsed->offset = slice(line, plus, end);
    parsed->rest = slice(line, end + 1, line.length);
    return plus > open + 2 && skip_hex(line, plus + 2) == end;
}

static size_t skip_spaces(struct text line, size_t position)
{
    while (position < line.length && line.bytes[position] == ' ') {
        position++;
    }
    return position;
}

static size_t frame_address(struct text line, size_t hash, struct raw_line *parsed)
{
    size_t digits = hash + 1;
    while (digits < line.length && line.bytes[digits] >= '0' && line.bytes[digits] <= '9') {
        digits++;
    }
    parsed->number = slice(line, hash + 1, digits);
    bool spaced = digits + 3 < line.length && line.bytes[digits] == ' ' && line.bytes[digits + 1] == '0' && line.bytes[digits + 2] == 'x';
    if (!spaced || parsed->number.length == 0) {
        return 0;
    }
    size_t after = skip_hex(line, digits + 3);
    parsed->address = slice(line, digits + 1, after);
    return after;
}

static bool parse_frame(struct text line, struct raw_line *parsed)
{
    size_t position = skip_spaces(line, 0);
    parsed->head = slice(line, 0, position);
    if (position + 1 >= line.length || line.bytes[position] != '#') {
        return false;
    }
    size_t after = frame_address(line, position, parsed);
    size_t open = after > 0 ? skip_spaces(line, after) : 0;
    return after > 0 && open > after && location_at(line, open, parsed);
}

static bool parse_summary(struct text line, struct raw_line *parsed)
{
    static const char marker[] = "SUMMARY: ";
    if (line.length < sizeof marker || memcmp(line.bytes, marker, sizeof marker - 1) != 0) {
        return false;
    }
    const char *open = memchr(line.bytes, '(', line.length);
    if (open == NULL || open == line.bytes || open[-1] != ' ') {
        return false;
    }
    size_t position = (size_t)(open - line.bytes);
    parsed->head = slice(line, 0, position - 1);
    return location_at(line, position, parsed);
}

static void parse_line(struct text line, struct raw_line *parsed)
{
    memset(parsed, 0, sizeof *parsed);
    parsed->whole = line;
    parsed->frame = parse_frame(line, parsed);
    parsed->summary = !parsed->frame && parse_summary(line, parsed);
}

static size_t split_lines(struct arena *arena, struct text text, struct raw_line **lines)
{
    size_t count = 0;
    for (size_t i = 0; i < text.length; i++) {
        count += text.bytes[i] == '\n' || i + 1 == text.length;
    }
    *lines = arena_allocate(arena, (count + 1) * sizeof **lines);
    size_t start = 0;
    size_t index = 0;
    for (size_t i = 0; i < text.length; i++) {
        if (text.bytes[i] == '\n' || i + 1 == text.length) {
            size_t end = text.bytes[i] == '\n' ? i : i + 1;
            parse_line(slice(text, start, end), &(*lines)[index++]);
            start = i + 1;
        }
    }
    return count;
}

static struct text queries_text(struct arena *arena, const struct raw_line *lines, size_t count, size_t *queries)
{
    struct buffer out;
    buffer_start(&out, arena);
    *queries = 0;
    for (size_t i = 0; i < count; i++) {
        if (lines[i].frame || lines[i].summary) {
            buffer_add_string(&out, "CODE \"");
            buffer_add_text(&out, lines[i].module);
            buffer_add_string(&out, "\" ");
            buffer_add_text(&out, lines[i].offset);
            buffer_add_byte(&out, '\n');
            ++*queries;
        }
    }
    return buffer_text(&out);
}

bool fuzz_symbolizer_run(const struct fuzz_setup *setup, const char *queries, const char *answers)
{
    int input = open(queries, O_RDONLY | O_CLOEXEC);
    int output = open(answers, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    pid_t child = input >= 0 && output >= 0 ? fork() : -1;
    if (child == 0) {
        int quiet = open("/dev/null", O_WRONLY);
        bool placed = dup2(input, STDIN_FILENO) >= 0 && dup2(output, STDOUT_FILENO) >= 0 && dup2(quiet, STDERR_FILENO) >= 0;
        char *const words[] = {(char *)(uintptr_t)setup->symbolizer, "--inlines", "--default-arch=x86_64", NULL};
        char *const nothing[] = {NULL};
        if (placed) {
            execve(setup->symbolizer, words, nothing);
        }
        _exit(127);
    }
    int status = 1;
    bool waited = child > 0 && waitpid(child, &status, 0) == child;
    close(input);
    close(output);
    return waited && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static struct text next_line(struct text text, size_t *cursor)
{
    size_t start = *cursor;
    const char *end = memchr(text.bytes + start, '\n', text.length - start);
    size_t stop = end != NULL ? (size_t)(end - text.bytes) : text.length;
    *cursor = stop + 1;
    return slice(text, start, stop);
}

static void allocate_answers(struct arena *arena, struct text text, size_t queries, struct answers *found)
{
    size_t lines = 1;
    for (size_t i = 0; i < text.length; i++) {
        lines += text.bytes[i] == '\n';
    }
    found->pairs = arena_allocate(arena, (lines / 2 + 1) * sizeof *found->pairs);
    found->first = arena_allocate(arena, (queries + 1) * sizeof *found->first);
    found->count = arena_allocate(arena, (queries + 1) * sizeof *found->count);
    memset(found->count, 0, (queries + 1) * sizeof *found->count);
    found->pair_count = 0;
}

static void read_answers(struct arena *arena, struct text text, size_t queries, struct answers *found)
{
    size_t cursor = 0;
    size_t query = 0;
    allocate_answers(arena, text, queries, found);
    while (query < queries && cursor < text.length) {
        struct text function = next_line(text, &cursor);
        if (function.length == 0) {
            query++;
            continue;
        }
        struct text location = cursor < text.length ? next_line(text, &cursor) : (struct text){"??", 2};
        if (found->count[query] == 0) {
            found->first[query] = found->pair_count;
        }
        found->pairs[found->pair_count++] = (struct answer_pair){function, location};
        found->count[query]++;
    }
}

static bool unknown(struct text value)
{
    return value.length >= 2 && value.bytes[0] == '?' && value.bytes[1] == '?';
}

static size_t find_last(struct text value, size_t before)
{
    while (before > 0 && value.bytes[before - 1] != ':') {
        before--;
    }
    return before > 0 ? before - 1 : value.length;
}

static void add_stripped(const struct rendering *rendering, struct text value)
{
    struct text prefix = rendering->prefix;
    if (prefix.length > 0 && value.length >= prefix.length && memcmp(value.bytes, prefix.bytes, prefix.length) == 0) {
        value = slice(value, prefix.length, value.length);
    }
    if (value.length > 2 && memcmp(value.bytes, "./", 2) == 0) {
        value = slice(value, 2, value.length);
    }
    buffer_add_text(rendering->out, value);
}

static void add_source(const struct rendering *rendering, struct text location)
{
    size_t column_at = find_last(location, location.length);
    size_t line_at = column_at < location.length ? find_last(location, column_at) : location.length;
    if (line_at == location.length) {
        add_stripped(rendering, location);
        return;
    }
    struct text line = slice(location, line_at + 1, column_at);
    struct text column = slice(location, column_at + 1, location.length);
    add_stripped(rendering, slice(location, 0, line_at));
    if (!text_is(line, "0")) {
        buffer_add_byte(rendering->out, ':');
        buffer_add_text(rendering->out, line);
        buffer_add_string(rendering->out, text_is(column, "0") ? "" : ":");
        buffer_add_text(rendering->out, text_is(column, "0") ? (struct text){"", 0} : column);
    }
}

static void add_location(const struct rendering *rendering, const struct raw_line *line, const struct answer_pair *pair)
{
    if (!unknown(pair->location)) {
        add_source(rendering, pair->location);
        return;
    }
    buffer_add_byte(rendering->out, '(');
    add_stripped(rendering, line->module);
    buffer_add_byte(rendering->out, '+');
    buffer_add_text(rendering->out, line->offset);
    buffer_add_byte(rendering->out, ')');
    buffer_add_text(rendering->out, line->rest);
}

static void render_frame(struct rendering *rendering, const struct raw_line *line, const struct answer_pair *pair)
{
    buffer_add_text(rendering->out, line->head);
    buffer_add_byte(rendering->out, '#');
    buffer_add_unsigned(rendering->out, rendering->counter++);
    buffer_add_byte(rendering->out, ' ');
    buffer_add_text(rendering->out, line->address);
    buffer_add_byte(rendering->out, ' ');
    if (!unknown(pair->function)) {
        buffer_add_string(rendering->out, "in ");
        buffer_add_text(rendering->out, pair->function);
        buffer_add_byte(rendering->out, ' ');
    }
    add_location(rendering, line, pair);
    buffer_add_byte(rendering->out, '\n');
}

static void render_summary(struct rendering *rendering, const struct raw_line *line, const struct answer_pair *pair)
{
    buffer_add_text(rendering->out, line->head);
    buffer_add_byte(rendering->out, ' ');
    add_location(rendering, line, pair);
    if (!unknown(pair->function)) {
        buffer_add_string(rendering->out, " in ");
        buffer_add_text(rendering->out, pair->function);
    }
    buffer_add_byte(rendering->out, '\n');
}

static void render_line(struct rendering *rendering, const struct raw_line *line, const struct answers *found, size_t query)
{
    bool asked = line->frame || line->summary;
    if (line->frame && text_is(line->number, "0")) {
        rendering->counter = 0;
    }
    if (!asked || found->count[query] == 0) {
        buffer_add_text(rendering->out, line->whole);
        buffer_add_byte(rendering->out, '\n');
        rendering->counter += line->frame;
        return;
    }
    const struct answer_pair *pairs = found->pairs + found->first[query];
    if (line->summary) {
        render_summary(rendering, line, pairs);
        return;
    }
    for (size_t i = 0; i < found->count[query]; i++) {
        render_frame(rendering, line, pairs + i);
    }
}

static struct text ask(const struct fuzz_setup *setup, struct text queries)
{
    struct text answers = {"", 0};
    const char *query_path = fuzz_path(setup->arena, setup->work, "queries.txt");
    const char *answer_path = fuzz_path(setup->arena, setup->work, "answers.txt");
    bool answered = queries.length > 0 && fuzz_write(query_path, queries) && fuzz_symbolizer_run(setup, query_path, answer_path);
    if (!answered || file_try_read(setup->arena, answer_path, &answers) != 0) {
        answers = (struct text){"", 0};
    }
    return answers;
}

static char current[4096];

bool fuzz_symbolize(const struct fuzz_setup *setup, const char *raw, const char *out)
{
    struct text text;
    struct raw_line *lines = NULL;
    size_t queries = 0;
    if (file_try_read(setup->arena, raw, &text) != 0 || getcwd(current, sizeof current - 1) == NULL) {
        return false;
    }
    size_t count = split_lines(setup->arena, text, &lines);
    struct answers found;
    struct text asked = queries_text(setup->arena, lines, count, &queries);
    read_answers(setup->arena, ask(setup, asked), queries, &found);
    struct buffer rendered;
    buffer_start(&rendered, setup->arena);
    struct rendering rendering = {&rendered, buffer_wrapped(setup->arena, current, text_of("/"), ""), 0};
    size_t query = 0;
    for (size_t i = 0; i < count; i++) {
        render_line(&rendering, &lines[i], &found, query);
        query += lines[i].frame || lines[i].summary;
    }
    return fuzz_write(out, buffer_text(&rendered));
}
