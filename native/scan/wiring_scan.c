#include "wiring.h"

#include "arguments.h"
#include "directory.h"
#include "file_io.h"
#include "tool.h"

#include <stdint.h>
#include <string.h>

enum wiring_option { INPUT, OUTPUT, CONFIRM, OPTION_COUNT };

enum { UNIT_LIMIT = 4096 };

static const struct option option_table[OPTION_COUNT] = {
    [INPUT] = {"--in", 1, true, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
    [CONFIRM] = {"--confirm", 1, false, {NULL, 0, 0}},
};

static bool prepare_unit(struct wiring_scan *scan, size_t unit, struct text bytes)
{
    struct catalog_unit *found = &scan->catalog.units[unit];
    memset(found, 0, sizeof *found);
    buffer_start(&found->checks, scan->catalog.work.arena);
    if (!catalog_tokenize(scan->catalog.work, bytes, &found->source)) {
        return false;
    }
    catalog_layouts_find(&scan->catalog, unit);
    catalog_constants_find(&scan->catalog, unit);
    catalog_objects_find(&scan->catalog, unit);
    wiring_objects_find(scan, unit);
    return true;
}

static bool has_objects(const struct wiring_scan *scan, size_t unit)
{
    const struct wiring_object *objects = scan->objects.items;
    for (size_t index = 0; index < scan->objects.count; index++) {
        if (objects[index].unit == unit) {
            return true;
        }
    }
    return false;
}

static void check_units(struct wiring_scan *scan)
{
    for (size_t unit = 0; unit < scan->catalog.unit_count; unit++) {
        wiring_forms_check(scan, unit);
        wiring_uses_check(scan, unit);
        if (has_objects(scan, unit)) {
            wiring_contract_checks(scan, unit);
        }
    }
}

bool wiring_scan_units(struct wiring_scan *scan, const struct text *units, size_t count)
{
    scan->catalog.units = arena_allocate(scan->catalog.work.arena, (count + 1) * sizeof *scan->catalog.units);
    scan->catalog.unit_count = count;
    scan->catalog.findings = json_new(scan->catalog.work.arena, JSON_ARRAY);
    scan->catalog.current_index = SIZE_MAX;
    scan->modules = json_new(scan->catalog.work.arena, JSON_ARRAY);
    for (size_t unit = 0; unit < count; unit++) {
        if (!prepare_unit(scan, unit, units[unit])) {
            return false;
        }
    }
    check_units(scan);
    return true;
}

static bool write_confirm(struct wiring_scan *scan, const char *directory, const struct text *units)
{
    for (size_t unit = 0; scan->catalog.findings->count == 0 && unit < scan->catalog.unit_count; unit++) {
        struct buffer name;
        buffer_start(&name, scan->catalog.work.arena);
        buffer_add_unsigned(&name, unit);
        buffer_add_string(&name, ".c");
        const char *path = directory_join(scan->catalog.work.arena, directory, buffer_text(&name));
        if (!tool_write_output(scan->catalog.work, path, catalog_checked_unit(&scan->catalog, unit, units[unit]))) {
            return false;
        }
    }
    return true;
}

static bool read_units(struct work work, const struct option *option, struct text **units)
{
    size_t count = option->values.count;
    if (count > UNIT_LIMIT) {
        return work_fail_literal(work, "UsageError", "wiring_scan: more than 4096 units");
    }
    *units = arena_allocate(work.arena, (count + 1) * sizeof **units);
    for (size_t index = 0; index < count; index++) {
        struct text path = list_text(&option->values, index);
        if (!file_read(work.arena, arena_copy(work.arena, path.bytes, path.length), &(*units)[index], work.failure)) {
            return false;
        }
    }
    return true;
}

static bool scan_files(struct work work, const struct option *options)
{
    struct text *units = NULL;
    struct json_value *document = NULL;
    struct wiring_scan scan;
    memset(&scan, 0, sizeof scan);
    scan.catalog.work = work;
    if (!read_units(work, &options[INPUT], &units) || !wiring_scan_units(&scan, units, options[INPUT].values.count)) {
        return false;
    }
    document = wiring_document(&scan);
    bool confirmed = options[CONFIRM].values.count == 0 || write_confirm(&scan, option_string(&options[CONFIRM]), units);
    return confirmed && tool_write_json(work, option_string(&options[OUTPUT]), document);
}

enum tool_exit wiring_scan_main(struct work work, int argument_count, char **arguments)
{
    struct option *options = arena_allocate(work.arena, sizeof option_table);
    memcpy(options, option_table, sizeof option_table);
    struct argument_parser parser = {"wiring_scan", options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool done = arguments_parse(work, &parser, argument_count, arguments) && scan_files(work, options);
    return done ? TOOL_DONE : tool_report(work.failure);
}
