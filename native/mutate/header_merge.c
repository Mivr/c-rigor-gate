#include "header_merge.h"

#include "header_paths.h"
#include "header_uses.h"
#include "json_files.h"
#include "literal_steps.h"
#include "process.h"
#include "pytext.h"
#include "report.h"
#include "sha256.h"
#include "tool_error.h"

#include <stdio.h>

enum { HEADER_ID_LENGTH = 16 };

enum merge_option { MERGE_SPEC, MERGE_OUT, MERGE_CELL, MERGE_ROOT };

static const struct option_spec merge_specs[] = {
    {"--spec", OPTION_VALUE, 1, true},
    {"--out", OPTION_VALUE, 1, true},
    {"--product-cell", OPTION_VALUE, 1, true},
    {"--product-root", OPTION_VALUE, 1, true},
};
static const struct option_parser merge_parser = {
    "tool.py", "usage: tool.py [-h] --spec SPEC --out OUT --product-cell CELL --product-root ROOT\n", merge_specs, 4};

struct merge_constant {
    struct text reading;
    struct text name;
    struct text function;
    struct text source;
    struct text path;
    struct text literal;
    struct json_value *uses;
    size_t begin;
    size_t end;
    size_t defining;
};

struct merge_object {
    size_t index;
    struct text target;
    struct text source;
    struct list paths;
    struct list readings;
};

struct merge {
    struct work work;
    struct header_place place;
    struct header_files files;
    const struct list *command;
    struct list constants;
    struct list objects;
    struct json_value *seen;
};

static struct text member(const struct json_value *object, const char *key)
{
    const struct json_value *value = json_get_literal(object, key);
    return value != NULL && value->kind == JSON_STRING ? value->string : text_of("");
}

static size_t number(const struct json_value *object, const char *key)
{
    const struct json_value *value = json_get_literal(object, key);
    return value != NULL && value->kind == JSON_INTEGER && value->integer >= 0 ? (size_t)value->integer : 0;
}

static struct json_value *constant_words(struct arena *arena, const struct json_value *entry)
{
    struct json_value *uses = json_get_literal(entry, "uses");
    if (uses != NULL && uses->kind == JSON_ARRAY) {
        return uses;
    }
    struct json_value *own = json_new(arena, JSON_ARRAY);
    json_append(arena, own, json_string(arena, member(entry, "name")));
    return own;
}

static void add_constant(struct merge *merge, const struct json_value *entry, struct text source)
{
    struct arena *arena = merge->work.arena;
    struct text reading = header_reading(arena, &merge->place, member(entry, "file"));
    struct text key = text_concat(arena, text_concat(arena, reading, text_of("\n")), member(entry, "name"));
    if (json_get(merge->seen, key) != NULL) {
        return;
    }
    json_put(arena, merge->seen, key, json_new(arena, JSON_TRUE));
    struct merge_constant *constant = list_add(arena, &merge->constants, sizeof *constant);
    *constant = (struct merge_constant){.reading = reading, .name = member(entry, "name"), .function = member(entry, "function"), .source = source};
    constant->begin = number(entry, "begin");
    constant->end = number(entry, "end");
    constant->uses = constant_words(arena, entry);
}

static bool read_lists(struct merge *merge, const struct json_value *lists)
{
    for (size_t i = 0; lists != NULL && i < lists->count; i++) {
        struct json_value *list = NULL;
        if (!json_file_read_at(merge->work, lists->items[i], &list)) {
            return false;
        }
        const struct json_value *reads = json_get_literal(list, "header_constants");
        for (size_t j = 0; reads != NULL && j < reads->count; j++) {
            add_constant(merge, reads->items[j], member(list, "file"));
        }
    }
    return true;
}

static bool run_dependencies(struct merge *merge, const struct json_value *entry, struct text *rule)
{
    struct arena *arena = merge->work.arena;
    struct list command = {NULL, 0, 0};
    for (size_t i = 0; i < merge->command->count; i++) {
        list_add_text(arena, &command, list_text(merge->command, i));
    }
    list_add_text(arena, &command, text_concat(arena, text_of("@"), member(entry, "argsfile")));
    list_add_text(arena, &command, text_of("-M"));
    list_add_text(arena, &command, member(entry, "src"));
    struct finished_process finished;
    if (!process_run(merge->work, &command, &finished)) {
        return false;
    }
    if (finished.return_code != 0) {
        fwrite(finished.errors.bytes, 1, finished.errors.length, stderr);
        return tool_exit_status(merge->work, "tool.py: the compiler failed listing the headers, with status ", finished.return_code);
    }
    *rule = finished.output;
    return true;
}

static bool add_object(struct merge *merge, const struct json_value *entry)
{
    struct arena *arena = merge->work.arena;
    struct text rule;
    if (!run_dependencies(merge, entry, &rule)) {
        return false;
    }
    struct merge_object *object = list_add(arena, &merge->objects, sizeof *object);
    *object = (struct merge_object){.index = merge->objects.count - 1, .target = member(entry, "target"), .source = member(entry, "src")};
    list_add_text(arena, &object->paths, object->source);
    list_add_text(arena, &object->readings, header_reading(arena, &merge->place, object->source));
    struct list found = header_dependencies(arena, rule);
    for (size_t i = 0; i < found.count; i++) {
        struct text path = list_text(&found, i);
        if (!text_equal(path, object->source) && header_is_product(arena, &merge->place, path)) {
            list_add_text(arena, &object->paths, path);
            list_add_text(arena, &object->readings, header_reading(arena, &merge->place, path));
        }
    }
    return true;
}

static size_t position_of(const struct merge_object *object, struct text reading)
{
    for (size_t i = 1; i < object->readings.count; i++) {
        if (text_equal(list_text(&object->readings, i), reading)) {
            return i;
        }
    }
    return object->readings.count;
}

static bool resolve(struct merge *merge, struct merge_constant *constant)
{
    const struct merge_object *objects = merge->objects.items;
    struct text contents;
    for (size_t i = 0; i < merge->objects.count && constant->path.length == 0; i++) {
        size_t place = position_of(&objects[i], constant->reading);
        constant->path = place < objects[i].paths.count ? list_text(&objects[i].paths, place) : constant->path;
    }
    if (constant->path.length == 0) {
        return tool_exit_literal(merge->work, "tool.py: no object of the test links includes the header of a constant");
    }
    const struct json_value *words = NULL;
    if (!header_file_text(&merge->files, constant->path, &contents) || !header_file_words(&merge->files, constant->path, &words)) {
        return false;
    }
    if (constant->end <= constant->begin || constant->end > contents.length) {
        return tool_exit_literal(merge->work, "tool.py: a constant's literal lies outside its header");
    }
    constant->literal = text_slice(contents, constant->begin, constant->end);
    constant->defining = header_word_count(words, constant->name);
    return true;
}

struct word_rule {
    const struct json_value *words;
    size_t least;
};

static bool any_word_beyond(const struct json_value *index, struct word_rule rule)
{
    bool beyond = header_word_count(index, text_of("##")) > 0;
    for (size_t i = 0; i < rule.words->count && !beyond; i++) {
        const struct json_value *word = rule.words->items[i];
        beyond = word->kind == JSON_STRING && header_word_count(index, word->string) > rule.least;
    }
    return beyond;
}

static bool file_uses(struct merge *merge, struct text path, struct word_rule rule, bool *uses)
{
    const struct json_value *words = NULL;
    if (!header_file_words(&merge->files, path, &words)) {
        return false;
    }
    *uses = any_word_beyond(words, rule);
    return true;
}

static bool object_uses(struct merge *merge, const struct merge_object *object, const struct merge_constant *constant, bool *uses)
{
    size_t header = position_of(object, constant->reading);
    *uses = false;
    for (size_t i = 0; header < object->paths.count && i < object->paths.count && !*uses; i++) {
        struct word_rule rule = {constant->uses, i == header ? 1 : 0};
        if (!file_uses(merge, list_text(&object->paths, i), rule, uses)) {
            return false;
        }
    }
    return true;
}

static struct json_value *object_entry(struct arena *arena, const struct merge_object *object, struct text reading)
{
    struct json_value *entry = json_new(arena, JSON_OBJECT);
    struct json_value *paths = json_new(arena, JSON_ARRAY);
    for (size_t i = 1; i < object->paths.count; i++) {
        if (text_equal(list_text(&object->readings, i), reading)) {
            json_append(arena, paths, json_string(arena, list_text(&object->paths, i)));
        }
    }
    json_put_literal(arena, entry, "object", json_integer(arena, (long long)object->index));
    json_put_text(arena, entry, "target", object->target);
    json_put_text(arena, entry, "src", object->source);
    json_put_literal(arena, entry, "paths", paths);
    return entry;
}

static bool find_users(struct merge *merge, const struct merge_constant *constant, struct json_value *users)
{
    struct arena *arena = merge->work.arena;
    const struct merge_object *objects = merge->objects.items;
    for (size_t i = 0; i < merge->objects.count; i++) {
        bool uses = false;
        if (!object_uses(merge, &objects[i], constant, &uses)) {
            return false;
        }
        if (uses) {
            json_append(arena, users, object_entry(arena, &objects[i], constant->reading));
        }
    }
    return true;
}

static struct json_value *header_mutant(struct arena *arena, const struct merge_constant *constant, struct text replacement)
{
    const struct text parts[] = {text_of("header-constant"), constant->reading, constant->name, constant->literal, replacement};
    struct buffer material;
    buffer_start(&material, arena);
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        buffer_add_text(&material, parts[i]);
        buffer_add_byte(&material, '\n');
    }
    struct json_value *mutant = json_new(arena, JSON_OBJECT);
    json_put_text(arena, mutant, "id", text_slice(sha256_text(arena, buffer_text(&material)), 0, HEADER_ID_LENGTH));
    json_put_text(arena, mutant, "replacement", replacement);
    return mutant;
}

static struct json_value *header_mutants(struct arena *arena, const struct merge_constant *constant)
{
    struct json_value *mutants = json_new(arena, JSON_ARRAY);
    struct named_steps steps;
    if (!literal_named_steps(arena, constant->literal, &steps)) {
        return mutants;
    }
    json_append(arena, mutants, header_mutant(arena, constant, steps.raised));
    if (steps.lowers) {
        json_append(arena, mutants, header_mutant(arena, constant, steps.lowered));
    }
    return mutants;
}

static bool render_constant(struct merge *merge, const struct merge_constant *constant, struct json_value *rendered)
{
    struct arena *arena = merge->work.arena;
    struct json_value *users = json_new(arena, JSON_ARRAY);
    if (!find_users(merge, constant, users)) {
        return false;
    }
    struct json_value *entry = json_new(arena, JSON_OBJECT);
    json_put_text(arena, entry, "file", constant->reading);
    json_put_literal(arena, entry, "begin", json_integer(arena, (long long)constant->begin));
    json_put_literal(arena, entry, "end", json_integer(arena, (long long)constant->end));
    json_put_text(arena, entry, "literal", constant->literal);
    json_put_text(arena, entry, "name", constant->name);
    json_put_text(arena, entry, "function", constant->function);
    json_put_text(arena, entry, "source", constant->source);
    json_put_literal(arena, entry, "uses", constant->uses);
    json_put_literal(arena, entry, "k", json_integer(arena, (long long)users->count));
    json_put_literal(arena, entry, "objects", users);
    json_put_literal(arena, entry, "mutants", header_mutants(arena, constant));
    json_append(arena, rendered, entry);
    return true;
}

static bool merge_all(struct merge *merge, const struct json_value *spec, struct json_value *rendered)
{
    const struct json_value *objects = json_get_literal(spec, "objects");
    if (!read_lists(merge, json_get_literal(spec, "lists"))) {
        return false;
    }
    for (size_t i = 0; merge->constants.count > 0 && objects != NULL && i < objects->count; i++) {
        if (!add_object(merge, objects->items[i])) {
            return false;
        }
    }
    struct merge_constant *constants = merge->constants.items;
    for (size_t i = 0; i < merge->constants.count; i++) {
        if (!resolve(merge, &constants[i]) || !render_constant(merge, &constants[i], rendered)) {
            return false;
        }
    }
    return true;
}

static void write_merged(const struct merge *merge, const char *out, struct json_value *constants)
{
    struct arena *arena = merge->work.arena;
    struct json_value *report = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, report, "objects", json_integer(arena, (long long)merge->objects.count));
    json_put_literal(arena, report, "constants", constants);
    json_file_write(merge->work, out, report);
}

int header_merge_run(struct work work, struct arguments arguments, const struct list *command)
{
    struct options options = {.arena = work.arena};
    enum options_outcome outcome = options_parse(&merge_parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
    }
    struct json_value *spec = NULL;
    struct merge merge = {.work = work, .command = command, .seen = json_new(work.arena, JSON_OBJECT)};
    struct json_value *constants = json_new(work.arena, JSON_ARRAY);
    header_files_open(work, &merge.files);
    merge.place = (struct header_place){text_of(options_last(&options, MERGE_ROOT)), text_of(options_last(&options, MERGE_CELL))};
    if (json_file_read(work, options_last(&options, MERGE_SPEC), &spec) && merge_all(&merge, spec, constants)) {
        write_merged(&merge, options_last(&options, MERGE_OUT), constants);
    }
    return tool_error_report(work.arena, work.failure);
}
