#include "catalog.h"

#include "arguments.h"
#include "directory.h"
#include "file_io.h"
#include "tool.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

enum catalog_option { NAME, INPUT, OUTPUT, CONFIRM, OPTION_COUNT };

enum { UNIT_LIMIT = 256, CONFIRM_DIRECTORY_MODE = 0777 };

static const struct option option_table[OPTION_COUNT] = {
    [NAME] = {"--name", 1, true, {NULL, 0, 0}},
    [INPUT] = {"--in", 1, true, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
    [CONFIRM] = {"--confirm", 1, false, {NULL, 0, 0}},
};

static bool prepare_unit(struct catalog_scan *scan, size_t unit, struct text bytes)
{
    struct catalog_unit *found = &scan->units[unit];
    memset(found, 0, sizeof *found);
    buffer_start(&found->checks, scan->work.arena);
    if (!catalog_tokenize(scan->work, bytes, &found->source)) {
        return false;
    }
    catalog_layouts_find(scan, unit);
    catalog_constants_find(scan, unit);
    catalog_objects_find(scan, unit);
    catalog_types_check(scan, unit);
    return true;
}

bool catalog_scan_units(struct catalog_scan *scan, struct text name, const struct text *units, size_t count)
{
    scan->units = arena_allocate(scan->work.arena, (count + 1) * sizeof *scan->units);
    scan->unit_count = count;
    scan->findings = json_new(scan->work.arena, JSON_ARRAY);
    scan->current_index = SIZE_MAX;
    scan->current = (struct text){"", 0};
    for (size_t unit = 0; unit < count; unit++) {
        if (!prepare_unit(scan, unit, units[unit])) {
            return false;
        }
    }
    catalog_book_read(scan, name);
    return true;
}

struct text catalog_checked_unit(struct catalog_scan *scan, size_t unit, struct text bytes)
{
    struct buffer out;
    buffer_start(&out, scan->work.arena);
    buffer_add_text(&out, bytes);
    buffer_add_string(&out, "\n");
    buffer_add_text(&out, buffer_text(&scan->units[unit].checks));
    return buffer_text(&out);
}

static bool make_confirm_directory(struct work work, const char *directory)
{
    if (mkdir(directory, CONFIRM_DIRECTORY_MODE) == 0) {
        return true;
    }
    int problem = errno;
    return (problem == EEXIST && directory_exists(directory)) || file_os_error(work.arena, problem, directory, work.failure);
}

static bool write_confirm(struct catalog_scan *scan, const char *directory, const struct text *units)
{
    if (!make_confirm_directory(scan->work, directory)) {
        return false;
    }
    if (scan->findings->count > 0) {
        return true;
    }
    for (size_t unit = 0; unit < scan->unit_count; unit++) {
        struct buffer name;
        buffer_start(&name, scan->work.arena);
        buffer_add_unsigned(&name, unit);
        buffer_add_string(&name, ".c");
        const char *path = directory_join(scan->work.arena, directory, buffer_text(&name));
        if (!tool_write_output(scan->work, path, catalog_checked_unit(scan, unit, units[unit]))) {
            return false;
        }
    }
    return true;
}

static bool read_units(struct work work, const struct option *option, struct text **units)
{
    size_t count = option->values.count;
    if (count > UNIT_LIMIT) {
        return work_fail_literal(work, "UsageError", "catalog_scan: more than 256 units");
    }
    *units = arena_allocate(work.arena, (count + 1) * sizeof **units);
    for (size_t i = 0; i < count; i++) {
        struct text path = list_text(&option->values, i);
        if (!file_read(work.arena, arena_copy(work.arena, path.bytes, path.length), &(*units)[i], work.failure)) {
            return false;
        }
    }
    return true;
}

static bool scan_files(struct work work, const struct option *options)
{
    struct text name = text_of(option_string(&options[NAME]));
    struct text *units = NULL;
    struct catalog_scan scan;
    memset(&scan, 0, sizeof scan);
    scan.work = work;
    if (!read_units(work, &options[INPUT], &units) || !catalog_scan_units(&scan, name, units, options[INPUT].values.count)) {
        return false;
    }
    bool confirmed = options[CONFIRM].values.count == 0 || write_confirm(&scan, option_string(&options[CONFIRM]), units);
    return confirmed && tool_write_json(work, option_string(&options[OUTPUT]), catalog_document(&scan, name));
}

enum tool_exit catalog_scan_main(struct work work, int argument_count, char **arguments)
{
    struct option *options = arena_allocate(work.arena, sizeof option_table);
    memcpy(options, option_table, sizeof option_table);
    struct argument_parser parser = {"catalog_scan", options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool done = arguments_parse(work, &parser, argument_count, arguments) && scan_files(work, options);
    return done ? TOOL_DONE : tool_report(work.failure);
}
