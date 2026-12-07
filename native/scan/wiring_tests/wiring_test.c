#include "wiring.h"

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

enum { UNIT_LIMIT = 4 };

struct scan_case {
    struct text name;
    struct text units[UNIT_LIMIT];
    size_t count;
    struct text from;
    struct text into;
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

static struct text *units_of(struct check_run *run, const struct scan_case *item)
{
    struct text *units = arena_allocate(run->arena, (item->count + 1) * sizeof *units);
    for (size_t i = 0; i < item->count; i++) {
        struct buffer unit;
        buffer_start(&unit, run->arena);
        buffer_add_text(&unit, read_vector(run, text_of("prelude"), ".i"));
        buffer_add_text(&unit, read_vector(run, item->units[i], ".i"));
        units[i] = buffer_text(&unit);
    }
    return units;
}

static struct json_value *scan_of(struct check_run *run, const struct scan_case *item, const struct text *units, struct wiring_scan *scan)
{
    struct failure *failure = arena_allocate(run->arena, sizeof *failure);
    failure_clear(failure);
    memset(scan, 0, sizeof *scan);
    scan->catalog.work = (struct work){run->arena, failure};
    return wiring_scan_units(scan, units, item->count) ? wiring_document(scan) : NULL;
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

static bool same_checks(struct check_run *run, const struct scan_case *item, struct wiring_scan *scan, const struct text *units)
{
    bool same = scan->catalog.findings->count == 0;
    for (size_t unit = 0; same && unit < item->count; unit++) {
        struct text expected = read_vector(run, item->name, unit_suffix(run, unit).bytes);
        same = expected.length > 0 && text_equal(catalog_checked_unit(&scan->catalog, unit, units[unit]), expected);
    }
    return same;
}

static void check_case(struct check_run *run, const struct scan_case *item)
{
    struct wiring_scan *scan = arena_allocate(run->arena, sizeof *scan);
    struct text found = {"", 0};
    struct text expected = read_vector(run, item->name, ".json");
    struct text *units = units_of(run, item);
    struct json_value *document = scan_of(run, item, units, scan);
    bool scanned = document != NULL && json_canonical_bytes(run->arena, document, &found, scan->catalog.work.failure);
    bool same = scanned && expected.length > 0 && text_equal(found, expected);
    if (scanned && !same) {
        printf("# got %.*s\n", (int)found.length, found.bytes);
    }
    report(run, same && same_checks(run, item, scan, units), "case", item->name);
}

static bool has_rule(const struct json_value *document, struct text rule)
{
    const struct json_value *findings = json_get_literal(document, "findings");
    for (size_t i = 0; findings != NULL && i < findings->count; i++) {
        const struct json_value *found = json_get_literal(findings->items[i], "rule");
        if (found != NULL && found->kind == JSON_STRING && text_equal(found->string, rule)) {
            return true;
        }
    }
    return false;
}

static bool replace_text(struct check_run *run, struct text *unit, struct text from, struct text into)
{
    const char *place = NULL;
    for (size_t i = 0; place == NULL && i + from.length <= unit->length; i++) {
        place = memcmp(unit->bytes + i, from.bytes, from.length) == 0 ? unit->bytes + i : NULL;
    }
    if (place == NULL || from.length == 0) {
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
    struct wiring_scan *scan = arena_allocate(run->arena, sizeof *scan);
    struct text *units = units_of(run, item);
    struct json_value *document = replace_text(run, &units[0], item->from, item->into) ? scan_of(run, item, units, scan) : NULL;
    const struct json_value *applications = document == NULL ? NULL : json_get_literal(document, "applications");
    bool red = document != NULL && has_rule(document, item->name) && applications != NULL && applications->count == 0;
    struct text found = {"", 0};
    if (!red && document != NULL && json_canonical_bytes(run->arena, json_get_literal(document, "findings"), &found, scan->catalog.work.failure)) {
        printf("# got %.*s", (int)found.length, found.bytes);
    }
    report(run, red, "fault", item->name);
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
    struct scan_case item = {{"", 0}, {{"", 0}}, 0, {"", 0}, {"", 0}};
    struct text kind = field_of(&line, '\t');
    item.name = field_of(&line, '\t');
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

int main(int argument_count, char **arguments)
{
    struct arena arena;
    arena_open(&arena);
    struct check_run run = {&arena, argument_count > 1 ? arguments[1] : ".", 0, 0};
    struct text cases = read_vector(&run, text_of("cases"), ".txt");
    struct text rest = cases;
    while (rest.length > 0) {
        run_line(&run, field_of(&rest, '\n'));
    }
    report(&run, cases.length > 0, "read", text_of("cases"));
    printf("1..%d\n", run.number);
    arena_close(&arena);
    return run.failed == 0 ? 0 : 1;
}
