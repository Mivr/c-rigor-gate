#include "catalog.h"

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

enum { UNIT_LIMIT = 4, ENTRY_PAST_LIMIT = CATALOG_ENTRY_LIMIT + 1 };

struct scan_case {
    struct text name;
    struct text catalog;
    struct text units[UNIT_LIMIT];
    size_t count;
    struct text from;
    struct text into;
};

static const char *const refused_inputs[] = {
    "struct open { uint8_t value; }; /* never closed",
    "static const char *text = \"never closed;",
    "typedef struct { uint8_t caf\xc3\xa9; } bad;",
    "typedef struct { uint8_t value; } nul\x01;",
    "typedef struct { uint8_t items<:2:>; } digraph;",
    "#define HIDDEN 1\nconst ev_catalog hidden = {0};",
    "typedef struct { uint8_t value; } plain;\n # define SPACED 2\n",
    "#line 4\n",
    "const ev_catalog hidden = <% 0 %>;",
};

static void report(struct check_run *run, bool passed, const char *what, struct text name)
{
    run->number++;
    run->failed += passed ? 0 : 1;
    printf("%s %d - %s %.*s\n", passed ? "ok" : "not ok", run->number, what, (int)name.length, name.bytes);
}

static struct text read_vector(struct check_run *run, struct text name, const char *suffix)
{
    struct buffer path;
    struct text contents = {"", 0};
    struct failure failure;
    failure_clear(&failure);
    buffer_start(&path, run->arena);
    buffer_add_string(&path, run->directory);
    buffer_add_string(&path, "/vectors/");
    buffer_add_text(&path, name);
    buffer_add_string(&path, suffix);
    buffer_add_byte(&path, '\0');
    if (!file_read(run->arena, path.bytes, &contents, &failure)) {
        fprintf(stderr, "cannot read %s\n", path.bytes);
    }
    return contents;
}

static struct text unit_text(struct check_run *run, struct text name)
{
    struct buffer unit;
    buffer_start(&unit, run->arena);
    buffer_add_text(&unit, read_vector(run, text_of("prelude"), ".i"));
    buffer_add_text(&unit, read_vector(run, name, ".i"));
    return buffer_text(&unit);
}

static bool scan_of(struct check_run *run, const struct scan_case *item, const struct text *units, struct catalog_scan *scan)
{
    struct failure *failure = arena_allocate(run->arena, sizeof *failure);
    failure_clear(failure);
    memset(scan, 0, sizeof *scan);
    scan->work = (struct work){run->arena, failure};
    return catalog_scan_units(scan, item->catalog, units, item->count);
}

static struct text *units_of(struct check_run *run, const struct scan_case *item)
{
    struct text *units = arena_allocate(run->arena, (item->count + 1) * sizeof *units);
    for (size_t i = 0; i < item->count; i++) {
        units[i] = unit_text(run, item->units[i]);
    }
    return units;
}

static struct text unit_suffix(struct check_run *run, size_t unit)
{
    struct buffer suffix;
    buffer_start(&suffix, run->arena);
    buffer_add_byte(&suffix, '.');
    buffer_add_unsigned(&suffix, unit);
    buffer_add_string(&suffix, ".confirm");
    buffer_add_byte(&suffix, '\0');
    return buffer_text(&suffix);
}

static bool same_checks(struct check_run *run, const struct scan_case *item, struct catalog_scan *scan, const struct text *units)
{
    bool same = true;
    for (size_t unit = 0; same && scan->findings->count == 0 && unit < item->count; unit++) {
        struct text expected = read_vector(run, item->name, unit_suffix(run, unit).bytes);
        same = expected.length > 0 && text_equal(catalog_checked_unit(scan, unit, units[unit]), expected);
    }
    return same;
}

static void check_case(struct check_run *run, const struct scan_case *item)
{
    struct catalog_scan *scan = arena_allocate(run->arena, sizeof *scan);
    struct text found = {"", 0};
    struct text expected = read_vector(run, item->name, ".json");
    struct text *units = units_of(run, item);
    bool scanned = scan_of(run, item, units, scan) && json_canonical_bytes(run->arena, catalog_document(scan, item->catalog), &found, scan->work.failure);
    bool same = scanned && expected.length > 0 && text_equal(found, expected);
    report(run, same && same_checks(run, item, scan, units), "case", item->name);
}

static bool has_rule(const struct json_value *findings, struct text rule)
{
    for (size_t i = 0; i < findings->count; i++) {
        const struct json_value *found = json_get_literal(findings->items[i], "rule");
        if (found != NULL && found->kind == JSON_STRING && text_equal(found->string, rule)) {
            return true;
        }
    }
    return false;
}

static const char *find_text(struct text within, struct text wanted)
{
    for (size_t i = 0; wanted.length > 0 && i + wanted.length <= within.length; i++) {
        if (memcmp(within.bytes + i, wanted.bytes, wanted.length) == 0) {
            return within.bytes + i;
        }
    }
    return NULL;
}

static bool replace_text(struct check_run *run, struct text *unit, struct text from, struct text into)
{
    const char *place = find_text(*unit, from);
    if (place == NULL) {
        return false;
    }
    size_t before = (size_t)(place - unit->bytes);
    struct buffer planted;
    buffer_start(&planted, run->arena);
    buffer_add(&planted, unit->bytes, before);
    buffer_add_text(&planted, into);
    buffer_add(&planted, place + from.length, unit->length - before - from.length);
    *unit = buffer_text(&planted);
    return true;
}

static void check_fault(struct check_run *run, const struct scan_case *item)
{
    struct catalog_scan *scan = arena_allocate(run->arena, sizeof *scan);
    struct text *units = units_of(run, item);
    bool planted = replace_text(run, &units[0], item->from, item->into) && scan_of(run, item, units, scan);
    const struct json_value *head = planted ? json_get_literal(catalog_document(scan, item->catalog), "head") : NULL;
    bool red = planted && has_rule(scan->findings, item->name) && head != NULL && head->kind == JSON_NULL;
    report(run, red, "fault", item->name);
}

static void check_refused(struct check_run *run)
{
    for (size_t i = 0; i < sizeof refused_inputs / sizeof refused_inputs[0]; i++) {
        struct catalog_scan *scan = arena_allocate(run->arena, sizeof *scan);
        struct scan_case item = {text_of("refused"), text_of("shop.orders"), {text_of(refused_inputs[i])}, 1, {"", 0}, {"", 0}};
        report(run, !scan_of(run, &item, item.units, scan), "refused", text_of("input"));
    }
}

static struct text many_entries(struct check_run *run)
{
    struct buffer list;
    struct text unit = unit_text(run, text_of("ok-runtime"));
    buffer_start(&list, run->arena);
    buffer_add_string(&list, "{&rt_stopped_entry");
    for (size_t row = 1; row < ENTRY_PAST_LIMIT; row++) {
        buffer_add_string(&list, ", &rt_stopped_entry");
    }
    buffer_add_byte(&list, '}');
    bool built = replace_text(run, &unit, text_of("{&rt_stopped_entry}"), buffer_text(&list)) &&
                 replace_text(run, &unit, text_of("rt_entries, 1,"), text_of("rt_entries, sizeof rt_entries / sizeof rt_entries[0],"));
    return built ? unit : text_of("");
}

static void check_entry_limit(struct check_run *run)
{
    struct catalog_scan *scan = arena_allocate(run->arena, sizeof *scan);
    struct scan_case item = {text_of("entry-count"), text_of("rt"), {many_entries(run)}, 1, {"", 0}, {"", 0}};
    bool scanned = scan_of(run, &item, item.units, scan);
    report(run, scanned && has_rule(scan->findings, text_of("entry-count")), "limit", text_of("entry-count"));
}

static struct text field_of(struct text *rest, char separator)
{
    const char *found = memchr(rest->bytes, separator, rest->length);
    size_t length = found == NULL ? rest->length : (size_t)(found - rest->bytes);
    struct text field = {rest->bytes, length};
    *rest = found == NULL ? (struct text){"", 0} : (struct text){found + 1, rest->length - length - 1};
    return field;
}

static bool read_units(struct text words, struct scan_case *item)
{
    while (words.length > 0 && item->count < UNIT_LIMIT) {
        item->units[item->count++] = field_of(&words, ' ');
    }
    return item->count > 0 && words.length == 0;
}

static void run_line(struct check_run *run, struct text line)
{
    struct scan_case item = {{"", 0}, {"", 0}, {{"", 0}}, 0, {"", 0}, {"", 0}};
    struct text kind = field_of(&line, '\t');
    item.name = field_of(&line, '\t');
    item.catalog = field_of(&line, '\t');
    bool read = read_units(field_of(&line, '\t'), &item);
    item.from = field_of(&line, '\t');
    item.into = field_of(&line, '\t');
    if (read && text_is(kind, "case") && item.from.length == 0) {
        check_case(run, &item);
    } else if (read && text_is(kind, "fault") && item.from.length > 0) {
        check_fault(run, &item);
    } else {
        report(run, false, "line", kind);
    }
}

static void run_cases(struct check_run *run)
{
    struct text cases = read_vector(run, text_of("cases"), ".txt");
    struct text rest = cases;
    while (rest.length > 0) {
        struct text line = field_of(&rest, '\n');
        run_line(run, line);
    }
    report(run, cases.length > 0, "read", text_of("cases"));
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
