#include "compile_header.h"

#include "compile_mutant.h"
#include "file_io.h"
#include "item_work.h"
#include "json_files.h"
#include "native_text.h"
#include "output_file.h"
#include "paths.h"
#include "pytext.h"
#include "report.h"
#include "scratch.h"
#include "tool_error.h"

enum header_option { HEADER_SPECS, HEADER_ITEM };
enum header_value { HEADER_ID, HEADER_SRC, HEADER_ARGSFILE, HEADER_OBJ, HEADER_INFO, HEADER_VALUES };

static const struct option_spec header_specs[] = {
    {"--specs", OPTION_VALUE, 1, true},
    {"--item", OPTION_GROUP, HEADER_VALUES, false},
};

static const struct option_parser header_parser = {"tool.py", "usage: tool.py [-h] --specs SPECS [--item ID SRC ARGSFILE OBJ INFO]\n", header_specs,
                                                   sizeof header_specs / sizeof header_specs[0]};

struct header_batch {
    struct work work;
    const struct list *command;
    struct json_value *specs;
};

struct header_item {
    const struct json_value *spec;
    char **values;
    struct text scratch;
    const char *overlay;
    const char *mutated;
};

static struct text spec_text(const struct json_value *spec, const char *key)
{
    const struct json_value *value = json_get_literal(spec, key);
    return value != NULL && value->kind == JSON_STRING ? value->string : text_of("");
}

static bool read_header_specs(struct header_batch *batch, const char *path)
{
    struct json_value *contents = NULL;
    if (!json_file_read(batch->work, path, &contents)) {
        return false;
    }
    const struct json_value *mutants = json_get_literal(contents, "mutants");
    for (size_t i = 0; mutants != NULL && mutants->kind == JSON_ARRAY && i < mutants->count; i++) {
        json_set(batch->work.arena, batch->specs, spec_text(mutants->items[i], "id"), mutants->items[i]);
    }
    return true;
}

static bool spec_bounds(const struct json_value *spec, size_t length, size_t *begin, size_t *end)
{
    const struct json_value *first = json_get_literal(spec, "begin");
    const struct json_value *last = json_get_literal(spec, "end");
    if (first == NULL || last == NULL || first->kind != JSON_INTEGER || last->kind != JSON_INTEGER || first->integer < 0) {
        return false;
    }
    *begin = (size_t)first->integer;
    *end = (size_t)last->integer;
    return *begin <= *end && *end <= length;
}

static bool write_header(struct work work, const struct header_item *item, const char *mutated)
{
    const struct json_value *paths = json_get_literal(item->spec, "paths");
    struct text data;
    const char *name = NULL;
    size_t begin = 0;
    size_t end = 0;
    if (paths == NULL || paths->kind != JSON_ARRAY || paths->count == 0 || paths->items[0]->kind != JSON_STRING) {
        return tool_exit_literal(work, "tool.py: a header mutant names no path of its header");
    }
    if (!json_file_name(work, paths->items[0], &name) || !file_read(work.arena, name, &data, work.failure)) {
        return false;
    }
    if (!spec_bounds(item->spec, data.length, &begin, &end) || !text_equal(text_slice(data, begin, end), spec_text(item->spec, "original"))) {
        return tool_exit_literal(work, "tool.py: the header no longer matches the header mutant");
    }
    struct text replaced = text_concat(work.arena, text_slice(data, 0, begin), spec_text(item->spec, "replacement"));
    return output_file_write(work.arena, mutated, text_concat(work.arena, replaced, text_from(data, end)), work.failure);
}

static struct json_value *overlay_root(struct arena *arena, struct text name, struct text contents)
{
    struct json_value *root = json_new(arena, JSON_OBJECT);
    json_put_text(arena, root, "type", text_of("file"));
    json_put_text(arena, root, "name", name);
    json_put_text(arena, root, "external-contents", contents);
    return root;
}

static bool add_roots(struct work work, const struct json_value *paths, const char *mutated, struct json_value *roots)
{
    struct json_value *seen = json_new(work.arena, JSON_OBJECT);
    struct text base;
    if (!file_current_directory(work.arena, &base, work.failure)) {
        return false;
    }
    for (size_t i = 0; i < paths->count; i++) {
        if (paths->items[i]->kind != JSON_STRING) {
            return tool_exit_literal(work, "tool.py: a path of a header mutant is not a string");
        }
        struct text name = path_absolute(work.arena, base, paths->items[i]->string);
        if (json_get(seen, name) == NULL) {
            json_set(work.arena, seen, name, json_new(work.arena, JSON_TRUE));
            json_append(work.arena, roots, overlay_root(work.arena, name, text_of(mutated)));
        }
    }
    return true;
}

static bool write_overlay(struct work work, const struct header_item *item, const char *mutated)
{
    struct json_value *overlay = json_new(work.arena, JSON_OBJECT);
    struct json_value *roots = json_new(work.arena, JSON_ARRAY);
    if (!add_roots(work, json_get_literal(item->spec, "paths"), mutated, roots)) {
        return false;
    }
    json_put_literal(work.arena, overlay, "version", json_integer(work.arena, 0));
    json_put_text(work.arena, overlay, "case-sensitive", text_of("true"));
    json_put_literal(work.arena, overlay, "use-external-names", json_new(work.arena, JSON_FALSE));
    json_put_literal(work.arena, overlay, "roots", roots);
    return json_file_write(work, item->overlay, overlay);
}

static struct list header_command(struct arena *arena, const struct list *command, const struct header_item *item)
{
    struct list words = {NULL, 0, 0};
    list_add_text(arena, &words, list_text(command, 0));
    list_add_text(arena, &words, text_concat(arena, text_of("@"), text_of(item->values[HEADER_ARGSFILE])));
    for (size_t i = 1; i < command->count; i++) {
        list_add_text(arena, &words, list_text(command, i));
    }
    if (item->overlay != NULL) {
        list_add_text(arena, &words, text_of("-ivfsoverlay"));
        list_add_text(arena, &words, text_of(item->overlay));
    }
    const char *const added[] = {"-c", item->values[HEADER_SRC], "-o", item->values[HEADER_OBJ]};
    for (size_t i = 0; i < sizeof added / sizeof added[0]; i++) {
        list_add_text(arena, &words, text_of(added[i]));
    }
    return words;
}

static bool prepare_overlay(struct work work, const struct header_batch *batch, struct header_item *item)
{
    struct text identity = native_text_decode(work.arena, item->values[HEADER_ID]);
    if (text_equal(identity, text_of("-"))) {
        return true;
    }
    item->spec = json_get(batch->specs, identity);
    if (item->spec == NULL) {
        return tool_exit_literal(work, "tool.py: a header mutant is not in the specs");
    }
    item->mutated = scratch_path(work.arena, item->scratch, "header.h");
    item->overlay = scratch_path(work.arena, item->scratch, "overlay.json");
    return write_header(work, item, item->mutated) && write_overlay(work, item, item->mutated);
}

static bool compile_header_item(struct work work, const struct header_batch *batch, char **values)
{
    struct header_item item = {.values = values};
    struct finished_process finished;
    if (!scratch_open(work, &item.scratch)) {
        return false;
    }
    bool done = prepare_overlay(work, batch, &item);
    struct list command = header_command(work.arena, batch->command, &item);
    struct compilation compilation = {&command, item.overlay == NULL, {NULL, 0}, item.overlay == NULL ? values[HEADER_SRC] : item.mutated, values[HEADER_OBJ],
                                      values[HEADER_INFO]};
    done = done && process_run(work, &command, &finished) && compile_finish(work, &compilation, &finished);
    bool closed = scratch_close(work, item.scratch);
    return done && closed;
}

static bool compile_own_header(const struct header_batch *batch, char **values)
{
    struct arena arena;
    bool done = compile_header_item(item_work_open(batch->work, &arena), batch, values);
    item_work_close(batch->work, &arena);
    return done;
}

int compile_header_run(struct work work, struct arguments arguments, const struct list *command)
{
    struct options options = {.arena = work.arena};
    enum options_outcome outcome = options_parse(&header_parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
    }
    struct header_batch batch = {.work = work, .command = command, .specs = json_new(work.arena, JSON_OBJECT)};
    bool done = command->count > 0 && read_header_specs(&batch, options_last(&options, HEADER_SPECS));
    for (size_t i = 0; done && i < options.count; i++) {
        done = options.uses[i].option != HEADER_ITEM || compile_own_header(&batch, options.uses[i].values);
    }
    if (command->count == 0) {
        tool_exit_literal(work, "tool.py: compile-header needs the compiler after --");
    }
    return tool_error_report(work.arena, work.failure);
}
