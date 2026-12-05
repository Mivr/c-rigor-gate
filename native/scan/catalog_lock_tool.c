#include "arguments.h"
#include "catalog_lock.h"
#include "file_io.h"
#include "json_read.h"
#include "tool.h"

#include <string.h>

enum lock_option { SCAN, OUTPUT, OPTION_COUNT };

static const struct option option_table[OPTION_COUNT] = {
    [SCAN] = {"--scan", 1, true, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
};

static bool lock_file(struct work work, const struct option *options)
{
    struct text bytes;
    struct json_value *scan = NULL;
    struct catalog_lock lock;
    struct text problem = {"", 0};
    if (!file_read(work.arena, option_string(&options[SCAN]), &bytes, work.failure) || !json_parse(work.arena, bytes, &scan, work.failure)) {
        return false;
    }
    if (!catalog_lock_of_scan(work.arena, scan, &lock, &problem)) {
        struct buffer message;
        buffer_start(&message, work.arena);
        buffer_add_string(&message, "catalog_lock: ");
        buffer_add_text(&message, problem);
        return work_fail(work, "ScanError", &message);
    }
    return tool_write_output(work, option_string(&options[OUTPUT]), catalog_lock_text(work.arena, &lock));
}

enum tool_exit catalog_lock_main(struct work work, int argument_count, char **arguments)
{
    struct option *options = arena_allocate(work.arena, sizeof option_table);
    memcpy(options, option_table, sizeof option_table);
    struct argument_parser parser = {"catalog_lock", options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool done = arguments_parse(work, &parser, argument_count, arguments) && lock_file(work, options);
    return done ? TOOL_DONE : tool_report(work.failure);
}
