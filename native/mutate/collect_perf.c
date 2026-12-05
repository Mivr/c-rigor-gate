#include "collect_perf.h"

#include "json_files.h"
#include "json_read.h"
#include "pylines.h"
#include "pytext.h"

#include <string.h>

static bool get(struct work work, const struct json_value *object, const char *key, struct json_value **value)
{
    return pyaccess_key(json_access(work), object, key, value);
}

static bool get_object(struct work work, const struct json_value *object, const char *key, struct json_value **value)
{
    return get(work, object, key, value) &&
           ((*value)->kind == JSON_OBJECT || pyaccess_no_attribute(json_access(work), *value, "items"));
}

static bool add_record(struct work work, struct text line, struct json_value *records)
{
    struct json_value *record = NULL;
    struct text stripped = pytext_strip(line);
    if (stripped.length == 0) {
        return true;
    }
    if (!json_parse_loose(work.arena, stripped, &record, work.failure)) {
        return false;
    }
    json_append(work.arena, records, record);
    return true;
}

static bool read_records(struct work work, const struct json_value *path, struct json_value **records)
{
    struct text contents;
    const char *name = NULL;
    *records = json_new(work.arena, JSON_ARRAY);
    if (!json_file_name(work, path, &name) || !pylines_read_text(work.arena, name, &contents, work.failure)) {
        return false;
    }
    while (contents.length > 0) {
        const char *end = memchr(contents.bytes, '\n', contents.length);
        size_t length = end == NULL ? contents.length : (size_t)(end - contents.bytes) + 1;
        if (!add_record(work, text_slice(contents, 0, length), *records)) {
            return false;
        }
        contents = text_slice(contents, length, contents.length);
    }
    return true;
}

static bool add_mutants(struct work work, const struct json_value *paths, struct json_value *mutants)
{
    for (size_t i = 0; i < paths->count; i++) {
        struct json_value *records = NULL;
        if (!read_records(work, paths->members[i].value, &records)) {
            return false;
        }
        json_put(work.arena, mutants, paths->members[i].key, records);
    }
    return true;
}

static bool add_target(struct work work, const struct json_value *entry, struct json_value *target)
{
    struct json_value *path = NULL;
    struct json_value *paths = NULL;
    struct json_value *baseline = NULL;
    struct json_value *mutants = json_new(work.arena, JSON_OBJECT);
    if (!get(work, entry, "baseline", &path) || !read_records(work, path, &baseline)) {
        return false;
    }
    if (!get_object(work, entry, "mutants", &paths) || !add_mutants(work, paths, mutants)) {
        return false;
    }
    json_put_literal(work.arena, target, "baseline", baseline);
    json_put_literal(work.arena, target, "mutants", mutants);
    return true;
}

static bool add_targets(struct work work, const struct json_value *manifest, struct json_value *targets)
{
    struct json_value *entries = NULL;
    if (!get_object(work, manifest, "targets", &entries)) {
        return false;
    }
    for (size_t i = 0; i < entries->count; i++) {
        struct json_value *target = json_new(work.arena, JSON_OBJECT);
        if (!add_target(work, entries->members[i].value, target)) {
            return false;
        }
        json_put(work.arena, targets, entries->members[i].key, target);
    }
    return true;
}

bool collect_perf(struct work work, const char *manifest_path, const char *out)
{
    struct json_value *manifest = NULL;
    struct json_value *label = NULL;
    struct json_value *targets = json_new(work.arena, JSON_OBJECT);
    struct json_value *report = json_new(work.arena, JSON_OBJECT);
    if (!json_file_read(work, manifest_path, &manifest) || !add_targets(work, manifest, targets) || !get(work, manifest, "label", &label)) {
        return false;
    }
    json_put_literal(work.arena, report, "schema", json_integer(work.arena, 1));
    json_put_literal(work.arena, report, "label", label);
    json_put_literal(work.arena, report, "targets", targets);
    return json_file_write(work, out, report);
}
