#include "catalog.h"
#include "catalog_confirm.h"

#include "file_io.h"
#include "json_write.h"

#include <stdio.h>
#include <string.h>

struct check_run {
    struct arena *arena;
    const char *directory;
    int number;
    int failed;
};

enum { WORD_LIMIT = 64, ROW_LIMIT = CATALOG_INDEX_LIMIT + 1 };

static const char *const refused_inputs[] = {
    "struct open { uint8_t value; }; /* never closed",
    "static const char *text = \"never closed;",
    "typedef struct { uint8_t caf\xc3\xa9; } bad;",
    "typedef struct { uint8_t value; } nul\x01;",
    "typedef struct { uint8_t items<:2:>; } digraph;",
    "#define HIDDEN 1\nstatic const struct catalog_entry catalog[] = {};",
    "typedef struct { uint8_t value; } plain;\n # define SPACED 2\n",
    "#line 4\n",
    "static const struct catalog_entry catalog[] = <% {.name = \"d\", .layout = \"x\", .external = 0} %>;",
};

static void report(struct check_run *run, bool passed, const char *what, const char *name)
{
    run->number++;
    run->failed += passed ? 0 : 1;
    printf("%s %d - %s %s\n", passed ? "ok" : "not ok", run->number, what, name);
}

static struct text read_vector(struct check_run *run, const char *name, const char *suffix)
{
    struct buffer path;
    struct text contents = {"", 0};
    struct failure failure;
    failure_clear(&failure);
    buffer_start(&path, run->arena);
    buffer_add_string(&path, run->directory);
    buffer_add_string(&path, "/vectors/");
    buffer_add_string(&path, name);
    buffer_add_string(&path, suffix);
    buffer_add_byte(&path, '\0');
    if (!file_read(run->arena, path.bytes, &contents, &failure)) {
        fprintf(stderr, "cannot read %s\n", path.bytes);
    }
    return contents;
}

static bool scan_document(struct check_run *run, struct text bytes, bool sourceless, struct text *canonical)
{
    struct failure failure;
    struct json_value *document = NULL;
    failure_clear(&failure);
    struct work work = {run->arena, &failure};
    if (!catalog_scan_text(work, text_of("test"), bytes, &document)) {
        return false;
    }
    if (sourceless) {
        json_set(run->arena, document, text_of("source_sha256"), json_new(run->arena, JSON_NULL));
    }
    return json_canonical_bytes(run->arena, document, canonical, &failure);
}

static bool scan_bytes(struct check_run *run, struct text bytes, struct text *canonical)
{
    return scan_document(run, bytes, false, canonical);
}

static void check_case(struct check_run *run, const char *name)
{
    struct text found = {"", 0};
    struct text expected = read_vector(run, name, ".json");
    bool scanned = scan_bytes(run, read_vector(run, name, ".i"), &found);
    report(run, scanned && expected.length > 0 && text_equal(found, expected), "case", name);
}

static void check_same(struct check_run *run, const char *first, const char *second)
{
    struct text left = {"", 0};
    struct text right = {"", 0};
    bool scanned = scan_document(run, read_vector(run, first, ".i"), true, &left) && scan_document(run, read_vector(run, second, ".i"), true, &right);
    report(run, scanned && text_equal(left, right), "same", second);
}

static bool confirm_of(struct check_run *run, struct text scanned, struct text given, struct text *checked)
{
    struct failure failure;
    struct json_value *document = NULL;
    failure_clear(&failure);
    struct work work = {run->arena, &failure};
    return catalog_scan_text(work, text_of("test"), scanned, &document) && confirm_text(work, document, given, checked);
}

static void check_confirm(struct check_run *run, const char *name)
{
    struct text found = {"", 0};
    struct text expected = read_vector(run, name, ".confirm");
    struct text source = read_vector(run, name, ".i");
    bool made = confirm_of(run, source, source, &found);
    report(run, made && expected.length > 0 && text_equal(found, expected), "confirm", name);
}

static void check_confirm_refused(struct check_run *run, const char *first, const char *second)
{
    struct text found = {"", 0};
    report(run, !confirm_of(run, read_vector(run, first, ".i"), read_vector(run, second, ".i"), &found), "confirm refused", second);
}

static void check_refused(struct check_run *run)
{
    for (size_t i = 0; i < sizeof refused_inputs / sizeof refused_inputs[0]; i++) {
        struct text found = {"", 0};
        report(run, !scan_bytes(run, text_of(refused_inputs[i]), &found), "refused", "input");
    }
}

static struct text many_rows(struct check_run *run)
{
    struct buffer text;
    buffer_start(&text, run->arena);
    buffer_add_string(&text, "typedef struct { uint32_t value; } item;\nstatic const struct catalog_entry catalog[] = {\n");
    for (unsigned long row = 0; row < ROW_LIMIT; row++) {
        buffer_add_string(&text, "{.name = \"e");
        buffer_add_unsigned(&text, row);
        buffer_add_string(&text, "\", .layout = \"item\", .external = 0},\n");
    }
    buffer_add_string(&text, "};\n");
    return buffer_text(&text);
}

static void check_entry_limit(struct check_run *run)
{
    struct failure failure;
    struct json_value *document = NULL;
    failure_clear(&failure);
    struct work work = {run->arena, &failure};
    bool scanned = catalog_scan_text(work, text_of("test"), many_rows(run), &document);
    const struct json_value *findings = scanned ? json_get_literal(document, "findings") : NULL;
    bool found = findings != NULL && findings->count == 1 && json_is_string(json_get_literal(findings->items[0], "rule"), "too-many-entries");
    report(run, found && json_get_literal(document, "head")->kind == JSON_NULL, "limit", "too-many-entries");
}

static void run_line(struct check_run *run, const char *line)
{
    char kind[WORD_LIMIT];
    char first[WORD_LIMIT];
    char second[WORD_LIMIT];
    int words = sscanf(line, "%63s %63s %63s", kind, first, second);
    if (words == 2 && strcmp(kind, "case") == 0) {
        check_case(run, first);
    } else if (words == 3 && strcmp(kind, "same") == 0) {
        check_same(run, first, second);
    } else if (words == 2 && strcmp(kind, "confirm") == 0) {
        check_confirm(run, first);
    } else if (words == 3 && strcmp(kind, "unconfirmed") == 0) {
        check_confirm_refused(run, first, second);
    } else {
        report(run, false, "line", line);
    }
}

static void run_cases(struct check_run *run)
{
    struct text cases = read_vector(run, "cases", ".txt");
    size_t start = 0;
    while (start < cases.length) {
        const char *found = memchr(cases.bytes + start, '\n', cases.length - start);
        size_t end = found == NULL ? cases.length : (size_t)(found - cases.bytes);
        struct buffer line;
        buffer_start(&line, run->arena);
        buffer_add(&line, cases.bytes + start, end - start);
        buffer_add_byte(&line, '\0');
        run_line(run, line.bytes);
        start = end + 1;
    }
    report(run, cases.length > 0, "read", "cases");
}

int main(int argument_count, char **arguments)
{
    struct arena arena;
    arena_open(&arena);
    struct check_run run = {&arena, argument_count > 1 ? arguments[1] : ".", 0, 0};
    run_cases(&run);
    check_refused(&run);
    check_entry_limit(&run);
    printf("1..%d\n", run.number);
    arena_close(&arena);
    return run.failed == 0 ? 0 : 1;
}
