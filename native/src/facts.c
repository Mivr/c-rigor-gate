#include "facts.h"

#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "json_read.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "utf8.h"

#include <stdlib.h>
#include <string.h>

const char *const facts_system_libs[] = {"pthread", "X11", "android", "log"};
static const char *const kinds[] = {"c_library", "c_binary", "c_test", "c_fuzz", "c_sim", "c_third_party", "c_android_so"};
static const char *const document_keys[] = {"schema", "label", "kind", "deps", "units", "system_libs"};

bool facts_patterns_compile(struct arena *arena, struct facts_patterns *patterns)
{
    return regex_compile(arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &patterns->label) &&
           regex_compile(arena, "[A-Za-z0-9_.$@]+", &patterns->symbol) &&
           regex_compile(arena, "(member|object|typedef) [A-Za-z_][A-Za-z0-9_]*", &patterns->stored) &&
           regex_compile(arena, "return|store|call [A-Za-z_][A-Za-z0-9_]*", &patterns->escape);
}

bool facts_fail_text(const struct facts_reader *reader, struct text why)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, reader->path);
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, why);
    return failure_raise(reader->failure, "InternalError", buffer_text(&message));
}

bool facts_fail(const struct facts_reader *reader, const char *why)
{
    return facts_fail_text(reader, text_of(why));
}

struct name_rule {
    const char *what;
    const struct regex *pattern;
};

static bool names_of(const struct facts_reader *reader, const struct json_value *value, struct name_rule rule, struct text_set *set)
{
    enum pycheck_names found = pycheck_names(reader->arena, value, rule.pattern, set);
    if (found == PYCHECK_NAMES_VALID) {
        return true;
    }
    struct buffer why;
    buffer_start(&why, reader->arena);
    buffer_add_string(&why, rule.what);
    buffer_add_string(&why, found == PYCHECK_NAMES_INVALID ? " must be a list of valid names" : " has duplicates");
    return facts_fail_text(reader, buffer_text(&why));
}

bool facts_strings(const struct facts_reader *reader, const struct json_value *value, const char *what, struct text_set *set)
{
    struct name_rule rule = {what, &reader->patterns.symbol};
    return names_of(reader, value, rule, set);
}

bool facts_label_strings(const struct facts_reader *reader, const struct json_value *value, const char *what, struct text_set *set)
{
    struct name_rule rule = {what, &reader->patterns.label};
    return names_of(reader, value, rule, set);
}

bool facts_fail_with(const struct facts_reader *reader, const char *what, const char *why)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, what);
    buffer_add_string(&message, why);
    return facts_fail_text(reader, buffer_text(&message));
}

bool facts_is_number(const struct json_value *value)
{
    return json_is_natural(value) && value->digits.length == 0 && (value->flags & JSON_NEGATIVE_ZERO) == 0;
}

bool facts_natural(const struct facts_reader *reader, struct json_value *value, const char *what, struct json_value **number)
{
    if (!facts_is_number(value)) {
        return facts_fail_with(reader, what, " must be a non-negative integer");
    }
    *number = value;
    return true;
}

bool facts_fail_repr(const struct facts_reader *reader, const char *why, const struct json_value *value)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, why);
    pyrepr_value(&message, value);
    return facts_fail_text(reader, buffer_text(&message));
}

bool facts_parse_json(const struct facts_reader *reader, struct text bytes, struct json_value **document)
{
    struct failure inner;
    failure_clear(&inner);
    if (json_parse(reader->arena, bytes, document, &inner)) {
        return true;
    }
    if (!failure_is_value_error(&inner)) {
        return failure_raise(reader->failure, inner.kind, inner.message);
    }
    struct buffer why;
    buffer_start(&why, reader->arena);
    buffer_add_string(&why, "not valid JSON: ");
    buffer_add_text(&why, inner.message);
    return facts_fail_text(reader, buffer_text(&why));
}

static bool document_shape(const struct facts_reader *reader, const struct json_value *document, bool *has_libs)
{
    *has_libs = document->kind == JSON_OBJECT && json_get_literal(document, "system_libs") != NULL;
    struct name_list keys = {document_keys, *has_libs ? 6 : 5};
    if (pycheck_exact_keys(document, keys)) {
        return true;
    }
    struct buffer why;
    buffer_start(&why, reader->arena);
    buffer_add_string(&why, "facts file must be an object with exactly the keys ");
    pycheck_sorted_names(&why, keys);
    return facts_fail_text(reader, buffer_text(&why));
}

static bool identity(const struct facts_reader *reader, const struct json_value *document, struct facts *facts)
{
    const struct json_value *label = json_get_literal(document, "label");
    const struct json_value *kind = json_get_literal(document, "kind");
    struct name_list kind_names = {kinds, 7};
    if (!json_number_equals(json_get_literal(document, "schema"), 1) || json_get_literal(document, "schema")->kind != JSON_INTEGER) {
        return facts_fail(reader, "unsupported schema");
    }
    if (label->kind != JSON_STRING || !regex_fullmatch(&reader->patterns.label, label->string)) {
        return facts_fail_repr(reader, "bad label ", label);
    }
    if (kind->kind != JSON_STRING || !pycheck_name_in(kind->string, kind_names)) {
        return facts_fail_repr(reader, "bad kind ", kind);
    }
    facts->label = label->string;
    facts->kind = kind->string;
    return facts_label_strings(reader, json_get_literal(document, "deps"), "deps", &facts->deps);
}

static bool units_complete(const struct json_value *units)
{
    for (size_t i = 0; i < units->count; i++) {
        const struct json_value *unit = units->items[i];
        if (unit->kind != JSON_OBJECT || json_get_literal(unit, "mutable") == NULL || json_get_literal(unit, "data") == NULL) {
            return false;
        }
    }
    return true;
}

static bool system_libs(const struct facts_reader *reader, const struct json_value *document, struct facts *facts)
{
    const struct json_value *libs = json_get_literal(document, "system_libs");
    bool third_party = text_is(facts->kind, "c_third_party");
    struct text_set allowed = text_set_of_literals(reader->arena, facts_system_libs, FACTS_SYSTEM_LIB_COUNT);
    facts->system_libs.items = NULL;
    facts->system_libs.count = 0;
    if (libs != NULL && !facts_strings(reader, libs, "system_libs", &facts->system_libs)) {
        return false;
    }
    if (!third_party && libs == NULL) {
        return facts_fail(reader, "every product target needs `system_libs`");
    }
    if (!text_set_is_subset(&facts->system_libs, &allowed)) {
        return facts_fail(reader, "system_libs may only name ['pthread', 'X11', 'android', 'log']");
    }
    if (facts->system_libs.count > 0 && !text_is(facts->kind, "c_library") && !text_is(facts->kind, "c_android_so")) {
        return facts_fail(reader, "only a c_library or a c_android_so has system_libs");
    }
    return true;
}

static bool units_of(const struct facts_reader *reader, const struct json_value *units, struct facts *facts)
{
    facts->units = arena_allocate(reader->arena, (units->count + 1) * sizeof *facts->units);
    facts->unit_count = units->count;
    struct text *names = arena_allocate(reader->arena, (units->count + 1) * sizeof *names);
    for (size_t i = 0; i < units->count; i++) {
        if (!facts_parse_unit(reader, units->items[i], &facts->units[i])) {
            return false;
        }
        names[i] = facts->units[i].name;
    }
    struct text_set unique;
    return text_set_build(reader->arena, names, units->count, &unique) || facts_fail(reader, "duplicate unit names");
}

bool facts_parse_bytes(const struct facts_reader *reader, struct text bytes, struct facts *facts)
{
    struct json_value *document = NULL;
    bool has_libs = false;
    if (!facts_parse_json(reader, bytes, &document) || !document_shape(reader, document, &has_libs) ||
        !identity(reader, document, facts)) {
        return false;
    }
    const struct json_value *units = json_get_literal(document, "units");
    if (units->kind != JSON_ARRAY) {
        return facts_fail(reader, "units must be a list");
    }
    if (!text_is(facts->kind, "c_third_party") && !units_complete(units)) {
        return facts_fail(reader, "every unit of a product target needs `mutable` and `data`");
    }
    return system_libs(reader, document, facts) && units_of(reader, units, facts);
}

bool facts_fail_path(const struct facts_reader *reader, const char *before, const char *after)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, before);
    buffer_add_string(&message, reader->path);
    buffer_add_string(&message, after);
    return failure_raise(reader->failure, "InternalError", buffer_text(&message));
}

static int compare_facts(const void *left, const void *right)
{
    return text_compare(((const struct facts *)left)->label, ((const struct facts *)right)->label);
}

static bool load_file(struct facts_reader *reader, struct facts_set *set)
{
    struct text bytes;
    struct facts *facts = &set->items[set->count];
    if (!file_read(reader->arena, reader->path, &bytes, reader->failure) || !facts_parse_bytes(reader, bytes, facts)) {
        return false;
    }
    set->count++;
    return true;
}

static bool second_file(struct facts_reader *reader, const struct facts_set *set, const char **paths)
{
    struct text *labels = arena_allocate(reader->arena, (set->count + 1) * sizeof *labels);
    for (size_t i = 0; i < set->count; i++) {
        labels[i] = set->items[i].label;
    }
    size_t repeat = text_first_repeat(reader->arena, labels, set->count);
    if (repeat == set->count) {
        return false;
    }
    failure_clear(reader->failure);
    reader->path = paths[repeat];
    struct buffer why;
    buffer_start(&why, reader->arena);
    buffer_add_string(&why, "second facts file for ");
    buffer_add_text(&why, labels[repeat]);
    facts_fail_text(reader, buffer_text(&why));
    return true;
}

struct facts_walk {
    const char *directory;
    const struct directory_listing *listing;
    struct facts_set *set;
    const char **paths;
};

static bool load_each(struct facts_reader *reader, const struct facts_walk *walk)
{
    for (size_t i = 0; i < walk->listing->count; i++) {
        reader->path = directory_join(reader->arena, walk->directory, walk->listing->names[i]);
        walk->paths[i] = reader->path;
        if (!text_ends_with(walk->listing->names[i], text_of(".json")) || !file_is_regular(reader->path) || path_is_link(reader->path)) {
            return facts_fail_path(reader, "", ": not a facts file (only regular *.json files belong here)");
        }
        if (!load_file(reader, walk->set)) {
            return false;
        }
    }
    return true;
}

static bool load_entries(struct facts_reader *reader, const char *directory, const struct directory_listing *listing,
                         struct facts_set *set)
{
    struct facts_walk walk = {directory, listing, set, arena_allocate(reader->arena, (listing->count + 1) * sizeof *walk.paths)};
    bool loaded = load_each(reader, &walk);
    if (second_file(reader, set, walk.paths)) {
        return false;
    }
    return loaded;
}

bool facts_load_directory(struct arena *arena, const char *directory, struct facts_set *set, struct failure *failure)
{
    struct facts_reader reader = {.arena = arena, .failure = failure, .path = directory};
    struct directory_listing listing;
    if (!directory_exists(directory)) {
        return facts_fail_path(&reader, "facts path is not a directory: ", "");
    }
    if (!facts_patterns_compile(arena, &reader.patterns) || !directory_list(arena, directory, &listing, failure)) {
        return false;
    }
    set->items = arena_allocate(arena, (listing.count + 1) * sizeof *set->items);
    set->count = 0;
    if (!load_entries(&reader, directory, &listing, set)) {
        return false;
    }
    if (set->count == 0) {
        reader.path = directory;
        return facts_fail_path(&reader, "no facts in ", "");
    }
    qsort(set->items, set->count, sizeof *set->items, compare_facts);
    return true;
}

const struct facts *facts_find(const struct facts_set *set, struct text label)
{
    struct facts key;
    memset(&key, 0, sizeof key);
    key.label = label;
    return set->count == 0 ? NULL : bsearch(&key, set->items, set->count, sizeof key, compare_facts);
}

static bool symbol_lines(struct arena *arena, struct text text, const struct regex *symbol, struct text_set *symbols)
{
    size_t count = 0;
    struct text *lines = arena_allocate(arena, (text.length + 2) * sizeof *lines);
    size_t start = 0;
    for (size_t i = 0; i <= text.length; i++) {
        if (i == text.length || text.bytes[i] == '\n') {
            lines[count].bytes = text.bytes + start;
            lines[count++].length = i - start;
            start = i + 1;
        }
    }
    count -= lines[count - 1].length == 0 ? 1 : 0;
    bool valid = count > 0;
    for (size_t i = 0; valid && i < count; i++) {
        valid = regex_fullmatch(symbol, lines[i]);
    }
    text_set_build(arena, lines, count, symbols);
    return valid;
}

bool facts_load_symbol_list(struct arena *arena, const char *path, struct text_set *symbols, struct failure *failure)
{
    struct text bytes;
    struct facts_patterns patterns;
    if (!file_read(arena, path, &bytes, failure) || !utf8_require_valid(arena, bytes, failure) ||
        !facts_patterns_compile(arena, &patterns)) {
        return false;
    }
    struct facts_reader reader = {arena, failure, path, patterns};
    return symbol_lines(arena, bytes, &patterns.symbol, symbols) || facts_fail_path(&reader, "", ": expected one symbol per line, at least one");
}

int fact_site_compare(const struct fact_site *left, const struct fact_site *right)
{
    int order = text_compare(left->name, right->name);
    if (order == 0) {
        order = text_compare(left->file, right->file);
    }
    return order != 0 ? order : json_integer_compare(left->line, right->line);
}

bool fact_site_equal(const struct fact_site *left, const struct fact_site *right)
{
    return fact_site_compare(left, right) == 0;
}

struct text_set facts_exports(struct arena *arena, const struct facts *facts)
{
    size_t count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        count += facts->units[i].defined.count;
    }
    struct text *all = arena_allocate(arena, (count + 1) * sizeof *all);
    count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        const struct text_set *defined = &facts->units[i].defined;
        if (defined->count > 0) {
            memcpy(all + count, defined->items, defined->count * sizeof *all);
        }
        count += defined->count;
    }
    struct text_set exports;
    text_set_build(arena, all, count, &exports);
    return exports;
}
