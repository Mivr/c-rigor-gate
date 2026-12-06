#include "collect.h"

#include "collect_header.h"
#include "json_files.h"
#include "pyrepr.h"
#include "pyvalue.h"

struct collecting {
    struct work work;
    struct json_value *manifest;
    struct json_value *mutants;
};

static bool get(struct work work, const struct json_value *object, const char *key, struct json_value **value)
{
    return pyaccess_key(json_access(work), object, key, value);
}

static bool get_file(struct work work, const struct json_value *object, const char *key, struct json_value **value)
{
    struct json_value *path = NULL;
    return get(work, object, key, &path) && json_file_read_at(work, path, value);
}

static bool copy_member(struct work work, const struct json_value *from, const char *key, struct json_value *into)
{
    struct json_value *value = NULL;
    if (!get(work, from, key, &value)) {
        return false;
    }
    json_put_literal(work.arena, into, key, value);
    return true;
}

static bool add_source(struct work work, const struct json_value *entry, const struct json_value *generated, struct json_value *sources)
{
    static const char *const copied[] = {"file", "sha256", "definitions", "functions", "skipped", "hidden"};
    static const char *const read[] = {"baseline", "baseline_o0", "original"};
    struct json_value *source = json_new(work.arena, JSON_OBJECT);
    for (size_t i = 0; i < sizeof copied / sizeof copied[0]; i++) {
        if (!copy_member(work, generated, copied[i], source)) {
            return false;
        }
    }
    for (size_t i = 0; i < sizeof read / sizeof read[0]; i++) {
        struct json_value *value = NULL;
        if (!get_file(work, entry, read[i], &value)) {
            return false;
        }
        json_put_literal(work.arena, source, read[i], value);
    }
    json_append(work.arena, sources, source);
    return true;
}

static bool refuse_assignment(struct work work, const struct json_value *compiled)
{
    if (compiled->kind == JSON_ARRAY) {
        return work_fail_literal(work, "TypeError", "list indices must be integers or slices, not str");
    }
    return pyaccess_raise_typed(json_access(work), "'", compiled, "' object does not support item assignment");
}

static bool add_low_level(struct work work, const struct json_value *paths, struct json_value *compiled)
{
    const struct json_value *path = json_get_literal(paths, "o0");
    if (path == NULL) {
        return true;
    }
    struct json_value *low = NULL;
    struct json_value *kept = json_new(work.arena, JSON_OBJECT);
    if (!json_file_read_at(work, path, &low) || !copy_member(work, low, "status", kept) || !copy_member(work, low, "hash", kept)) {
        return false;
    }
    if (compiled->kind != JSON_OBJECT) {
        return refuse_assignment(work, compiled);
    }
    json_set_literal(work.arena, compiled, "o0", kept);
    return true;
}

static bool check_members(struct work work, const struct json_value *value)
{
    bool is_empty = (value->kind == JSON_ARRAY && value->count == 0) || json_is_string(value, "");
    return value->kind == JSON_OBJECT || is_empty || pyaccess_raise_typed(json_access(work), "'", value, "' object is not iterable");
}

bool collect_runs(struct work work, const struct json_value *paths, struct json_value *runs)
{
    struct json_value *files = NULL;
    const struct json_value *items = NULL;
    if (!get(work, paths, "runs", &files) || !pyaccess_items(json_access(work), files, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        struct json_value *group = NULL;
        struct json_value *records = NULL;
        if (!json_file_read_at(work, items->items[i], &group) || !get(work, group, "runs", &records)) {
            return false;
        }
        if (!check_members(work, records)) {
            return false;
        }
        for (size_t member = 0; member < records->count; member++) {
            json_set(work.arena, runs, records->members[member].key, records->members[member].value);
        }
    }
    return true;
}

static bool paths_of(struct work work, const struct json_value *extra, const struct json_value *mutant, struct json_value **paths)
{
    struct json_value *identity = NULL;
    if (!check_members(work, mutant) || !get(work, mutant, "id", &identity)) {
        return false;
    }
    if (identity->kind == JSON_STRING || extra->kind != JSON_OBJECT) {
        return pyaccess_key_text(json_access(work), extra, identity->string, paths);
    }
    struct buffer message;
    buffer_start(&message, work.arena);
    pyrepr_value(&message, identity);
    return pyvalue_hashable(json_access(work), identity) && work_fail(work, "KeyError", &message);
}

static bool add_mutant(struct collecting *collecting, const struct json_value *extra, struct json_value *mutant)
{
    struct work work = collecting->work;
    struct json_value *paths = NULL;
    struct json_value *compiled = NULL;
    struct json_value *runs = json_new(work.arena, JSON_OBJECT);
    if (!paths_of(work, extra, mutant, &paths)) {
        return false;
    }
    if (!get_file(work, paths, "info", &compiled) || !add_low_level(work, paths, compiled) || !collect_runs(work, paths, runs)) {
        return false;
    }
    json_set_literal(work.arena, mutant, "compile", compiled);
    json_set_literal(work.arena, mutant, "runs", runs);
    json_append(work.arena, collecting->mutants, mutant);
    return true;
}

static bool extra_of(const struct collecting *collecting, const struct json_value *entry, struct json_value **extra)
{
    struct work work = collecting->work;
    struct json_value *all = NULL;
    struct json_value *name = NULL;
    if (!get(work, collecting->manifest, "mutants", &all)) {
        return false;
    }
    if (all->kind != JSON_OBJECT) {
        return pyaccess_no_attribute(json_access(work), all, "get");
    }
    if (!get(work, entry, "rel", &name) || !pyvalue_hashable(json_access(work), name)) {
        return false;
    }
    *extra = name->kind == JSON_STRING ? json_get(all, name->string) : NULL;
    *extra = *extra == NULL ? json_new(work.arena, JSON_OBJECT) : *extra;
    return true;
}

static bool collect_entry(struct collecting *collecting, const struct json_value *entry, struct json_value *sources)
{
    struct work work = collecting->work;
    struct json_value *generated = NULL;
    struct json_value *extra = NULL;
    struct json_value *mutants = NULL;
    const struct json_value *items = NULL;
    if (!get_file(work, entry, "gen", &generated) || !add_source(work, entry, generated, sources) || !extra_of(collecting, entry, &extra)) {
        return false;
    }
    if (!get(work, generated, "mutants", &mutants) || !pyaccess_items(json_access(work), mutants, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        if (!add_mutant(collecting, extra, items->items[i])) {
            return false;
        }
    }
    return true;
}

static bool collect_sources(struct collecting *collecting, struct json_value *sources)
{
    struct json_value *entries = NULL;
    const struct json_value *items = NULL;
    struct work work = collecting->work;
    if (!get(work, collecting->manifest, "sources", &entries) || !pyaccess_items(json_access(work), entries, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        if (!collect_entry(collecting, items->items[i], sources)) {
            return false;
        }
    }
    return true;
}

static bool collect_baseline(const struct collecting *collecting, struct json_value *baseline)
{
    struct work work = collecting->work;
    struct json_value *paths = NULL;
    if (!get(work, collecting->manifest, "baseline_runs", &paths)) {
        return false;
    }
    for (size_t i = 0; paths->kind == JSON_OBJECT && i < paths->count; i++) {
        struct json_value *record = NULL;
        if (!json_file_read_at(work, paths->members[i].value, &record)) {
            return false;
        }
        json_put(work.arena, baseline, paths->members[i].key, record);
    }
    return paths->kind == JSON_OBJECT || pyaccess_no_attribute(json_access(work), paths, "items");
}

static bool collect_header_constants(struct work work, const struct json_value *manifest, struct json_value *report)
{
    const struct json_value *path = json_get_literal(manifest, "header_constants");
    struct json_value *merged = NULL;
    if (path == NULL) {
        return true;
    }
    if (!json_file_read_at(work, path, &merged)) {
        return false;
    }
    json_put_literal(work.arena, report, "header_constants", merged);
    return collect_header_mutants(work, manifest, merged, report);
}

bool collect_report(struct work work, const char *manifest_path, const char *out)
{
    struct collecting collecting = {.work = work, .mutants = json_new(work.arena, JSON_ARRAY)};
    struct json_value *sources = json_new(work.arena, JSON_ARRAY);
    struct json_value *baseline = json_new(work.arena, JSON_OBJECT);
    struct json_value *report = json_new(work.arena, JSON_OBJECT);
    if (!json_file_read(work, manifest_path, &collecting.manifest) || !collect_sources(&collecting, sources) ||
        !collect_baseline(&collecting, baseline)) {
        return false;
    }
    json_put_literal(work.arena, report, "schema", json_integer(work.arena, 1));
    json_put_literal(work.arena, report, "sources", sources);
    json_put_literal(work.arena, report, "baseline_runs", baseline);
    json_put_literal(work.arena, report, "mutants", collecting.mutants);
    return copy_member(work, collecting.manifest, "label", report) && copy_member(work, collecting.manifest, "tests", report) &&
           collect_header_constants(work, collecting.manifest, report) && json_file_write(work, out, report);
}
