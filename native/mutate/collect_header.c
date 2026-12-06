#include "collect_header.h"

#include "json_files.h"
#include "pytext.h"
#include "sha256.h"
#include "tool_error.h"

struct header_objects {
    struct json_value *own;
    struct json_value *base;
    struct json_value *low;
    struct json_value *base_low;
};

struct header_collecting {
    struct work work;
    const struct json_value *entries;
    const struct json_value *sources;
    struct json_value *mutants;
};

static bool read_record(struct work work, const struct json_value *object, const char *key, struct json_value *into)
{
    const struct json_value *path = json_get_literal(object, key);
    struct json_value *record = NULL;
    if (path == NULL) {
        return true;
    }
    if (!json_file_read_at(work, path, &record)) {
        return false;
    }
    json_append(work.arena, into, record);
    return true;
}

static bool objects_complete(struct work work, const struct header_objects *read)
{
    if (read->own->count == 0) {
        return tool_exit_literal(work, "tool.py: a header mutant has no compiled objects");
    }
    bool lows = read->low->count == 0 || read->low->count == read->own->count;
    if (read->base->count != read->own->count || read->base_low->count != read->low->count || !lows) {
        return tool_exit_literal(work, "tool.py: an object of a header mutant lacks its baseline or its -O0 record");
    }
    return true;
}

static bool object_paired(const struct json_value *entry)
{
    bool own = json_get_literal(entry, "info") != NULL;
    bool low = json_get_literal(entry, "o0") != NULL;
    return own == (json_get_literal(entry, "base") != NULL) && low == (json_get_literal(entry, "base_o0") != NULL);
}

static bool read_objects(struct work work, const struct json_value *objects, struct header_objects *read)
{
    const char *const keys[] = {"info", "base", "o0", "base_o0"};
    struct json_value *lists[] = {read->own, read->base, read->low, read->base_low};
    for (size_t i = 0; objects != NULL && objects->kind == JSON_ARRAY && i < objects->count; i++) {
        if (!object_paired(objects->items[i])) {
            return tool_exit_literal(work, "tool.py: an object of a header mutant lacks its baseline or its -O0 record");
        }
        for (size_t key = 0; key < sizeof keys / sizeof keys[0]; key++) {
            if (!read_record(work, objects->items[i], keys[key], lists[key])) {
                return false;
            }
        }
    }
    return objects_complete(work, read);
}

static struct text record_text(const struct json_value *record, const char *key)
{
    const struct json_value *value = json_get_literal(record, key);
    return value != NULL && value->kind == JSON_STRING ? value->string : text_of("");
}

static const struct json_value *first_failed(const struct json_value *records)
{
    for (size_t i = 0; i < records->count; i++) {
        if (!text_equal(record_text(records->items[i], "status"), text_of("ok"))) {
            return records->items[i];
        }
    }
    return NULL;
}

static struct text joined_hash(struct arena *arena, const struct json_value *records)
{
    struct buffer joined;
    buffer_start(&joined, arena);
    for (size_t i = 0; i < records->count; i++) {
        buffer_add_text(&joined, record_text(records->items[i], "hash"));
        buffer_add_byte(&joined, '\n');
    }
    return sha256_text(arena, buffer_text(&joined));
}

static struct json_value *combined(struct arena *arena, const struct json_value *records)
{
    const struct json_value *failed = first_failed(records);
    struct json_value *record = json_new(arena, JSON_OBJECT);
    json_put_text(arena, record, "status", failed == NULL ? text_of("ok") : record_text(failed, "status"));
    json_put_text(arena, record, "hash", failed == NULL ? joined_hash(arena, records) : text_of(""));
    if (failed != NULL && json_get_literal(failed, "detail") != NULL) {
        json_put_literal(arena, record, "detail", json_get_literal(failed, "detail"));
    }
    return record;
}

static struct json_value *compile_of(struct arena *arena, const struct header_objects *read)
{
    struct json_value *compiled = combined(arena, read->own);
    if (read->low->count == read->own->count) {
        struct json_value *low = combined(arena, read->low);
        struct json_value *kept = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, kept, "status", json_get_literal(low, "status"));
        json_put_literal(arena, kept, "hash", json_get_literal(low, "hash"));
        json_put_literal(arena, compiled, "o0", kept);
    }
    return compiled;
}

static struct json_value *header_of(struct arena *arena, const struct json_value *constant, const struct header_objects *read)
{
    struct json_value *header = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, header, "file", json_get_literal(constant, "file"));
    json_put_literal(arena, header, "name", json_get_literal(constant, "name"));
    json_put_literal(arena, header, "k", json_get_literal(constant, "k"));
    json_put_text(arena, header, "baseline", joined_hash(arena, read->base));
    json_put_text(arena, header, "baseline_o0", read->base_low->count == read->own->count ? joined_hash(arena, read->base_low) : text_of(""));
    return header;
}

static long long function_line(const struct json_value *sources, struct text file, struct text function)
{
    for (size_t i = 0; sources != NULL && i < sources->count; i++) {
        const struct json_value *functions = json_get_literal(sources->items[i], "functions");
        bool same = text_equal(record_text(sources->items[i], "file"), file);
        for (size_t j = 0; same && functions != NULL && j < functions->count; j++) {
            const struct json_value *line = json_get_literal(functions->items[j], "line");
            if (text_equal(record_text(functions->items[j], "name"), function) && line != NULL && line->kind == JSON_INTEGER) {
                return line->integer;
            }
        }
    }
    return 0;
}

static struct json_value *mutant_of(struct arena *arena, const struct json_value *constant, const struct json_value *mutant)
{
    struct json_value *record = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, record, "id", json_get_literal(mutant, "id"));
    json_put_literal(arena, record, "file", json_get_literal(constant, "source"));
    json_put_literal(arena, record, "begin_offset", json_get_literal(constant, "begin"));
    json_put_literal(arena, record, "end_offset", json_get_literal(constant, "end"));
    json_put_literal(arena, record, "original", json_get_literal(constant, "literal"));
    json_put_literal(arena, record, "replacement", json_get_literal(mutant, "replacement"));
    json_put_text(arena, record, "operator", text_of("header-constant"));
    json_put_literal(arena, record, "function", json_get_literal(constant, "function"));
    return record;
}

static bool add_header_mutant(struct header_collecting *collecting, const struct json_value *constant, const struct json_value *mutant)
{
    struct work work = collecting->work;
    struct arena *arena = work.arena;
    const struct json_value *entry = json_get(collecting->entries, record_text(mutant, "id"));
    struct header_objects read = {json_new(arena, JSON_ARRAY), json_new(arena, JSON_ARRAY), json_new(arena, JSON_ARRAY), json_new(arena, JSON_ARRAY)};
    struct json_value *runs = json_new(arena, JSON_OBJECT);
    if (entry == NULL) {
        return tool_exit_literal(work, "tool.py: a header mutant of the merged constants has no entry in the manifest");
    }
    if (!read_objects(work, json_get_literal(entry, "objects"), &read) || !collect_runs(work, entry, runs)) {
        return false;
    }
    struct json_value *record = mutant_of(arena, constant, mutant);
    long long line = function_line(collecting->sources, record_text(constant, "source"), record_text(constant, "function"));
    json_put_literal(arena, record, "line", json_integer(arena, line));
    json_put_literal(arena, record, "compile", compile_of(arena, &read));
    json_put_literal(arena, record, "runs", runs);
    json_put_literal(arena, record, "header", header_of(arena, constant, &read));
    json_append(arena, collecting->mutants, record);
    return true;
}

bool collect_header_mutants(struct work work, const struct json_value *manifest, const struct json_value *merged, struct json_value *report)
{
    struct header_collecting collecting = {work, json_get_literal(manifest, "header_mutants"), json_get_literal(report, "sources"),
                                           json_get_literal(report, "mutants")};
    const struct json_value *constants = json_get_literal(merged, "constants");
    if (collecting.entries == NULL || collecting.entries->kind != JSON_OBJECT) {
        collecting.entries = json_new(work.arena, JSON_OBJECT);
    }
    for (size_t i = 0; constants != NULL && constants->kind == JSON_ARRAY && i < constants->count; i++) {
        const struct json_value *mutants = json_get_literal(constants->items[i], "mutants");
        for (size_t j = 0; mutants != NULL && j < mutants->count; j++) {
            if (!add_header_mutant(&collecting, constants->items[i], mutants->items[j])) {
                return false;
            }
        }
    }
    return true;
}
