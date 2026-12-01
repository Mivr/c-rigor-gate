#include "results_dir.h"

#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "json_read.h"
#include "pyvalue.h"
#include "regex.h"
#include "utf8.h"

#include <stdlib.h>
#include <string.h>

static const char index_name[] = "index.json";
static const char label_pattern[] = "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+";
static const char ident_pattern[] = "[A-Za-z0-9_][A-Za-z0-9_.-]*";

bool results_fail(struct judge_context *context, const char *gate, struct text where, const char *why)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, gate);
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, where);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, why);
    return judge_internal_error(context, buffer_text(&message));
}

char *results_path(struct arena *arena, const char *directory, struct text ident, const char *suffix)
{
    struct buffer name;
    buffer_start(&name, arena);
    buffer_add_text(&name, ident);
    buffer_add_string(&name, suffix);
    return directory_join(arena, directory, buffer_text(&name));
}

static bool wrapped(struct judge_context *context, const char *path, const struct failure *inner, const char *what)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, path);
    buffer_add_string(&message, what);
    buffer_add_text(&message, inner->message);
    return judge_internal_error(context, buffer_text(&message));
}

bool results_json(struct judge_context *context, const char *path, bool wrap, struct json_value **document)
{
    struct text bytes;
    struct failure inner;
    failure_clear(&inner);
    if (!file_read(context->arena, path, &bytes, context->failure)) {
        return false;
    }
    if (json_parse(context->arena, bytes, document, &inner)) {
        return true;
    }
    if (!wrap || !failure_is_value_error(&inner)) {
        return failure_raise(context->failure, inner.kind, inner.message);
    }
    return wrapped(context, path, &inner, " is not valid JSON: ");
}

bool results_text(struct judge_context *context, const char *path, struct text *text)
{
    struct failure inner;
    failure_clear(&inner);
    if (!file_read(context->arena, path, text, context->failure)) {
        return false;
    }
    return utf8_require_valid(context->arena, *text, &inner) || wrapped(context, path, &inner, " is not UTF-8: ");
}

static int compare_entries(const void *left, const void *right)
{
    return text_compare(((const struct results_entry *)left)->label, ((const struct results_entry *)right)->label);
}

struct index_check {
    struct regex label;
    struct regex ident;
};

static bool entry_valid(const struct index_check *check, const struct json_member *member)
{
    return regex_fullmatch(&check->label, member->key) && member->value->kind == JSON_STRING &&
           regex_fullmatch(&check->ident, member->value->string);
}

static bool index_hashable(struct judge_context *context, const struct json_value *document)
{
    for (size_t i = 0; document->kind == JSON_OBJECT && i < document->count; i++) {
        if (!pyvalue_hashable(judge_access(context), document->members[i].value)) {
            return false;
        }
    }
    return true;
}

static bool index_valid(struct judge_context *context, const struct json_value *document, struct results_index *index)
{
    struct index_check check;
    bool valid = document->kind == JSON_OBJECT && regex_compile(context->arena, label_pattern, &check.label) &&
                 regex_compile(context->arena, ident_pattern, &check.ident);
    index->count = valid ? document->count : 0;
    index->entries = arena_allocate(context->arena, (index->count + 1) * sizeof *index->entries);
    struct text *idents = arena_allocate(context->arena, (index->count + 1) * sizeof *idents);
    for (size_t i = 0; valid && i < index->count; i++) {
        valid = entry_valid(&check, &document->members[i]);
        index->entries[i].label = document->members[i].key;
        index->entries[i].ident = valid ? document->members[i].value->string : text_of("");
        idents[i] = index->entries[i].ident;
    }
    return valid && text_set_build(context->arena, idents, index->count, &index->idents);
}

static bool allowed(const struct results_spec *spec, const struct results_index *index, struct text name)
{
    if (text_is(name, index_name)) {
        return true;
    }
    for (size_t i = 0; i < spec->suffix_count; i++) {
        size_t length = strlen(spec->suffixes[i]);
        bool ends = name.length >= length && memcmp(name.bytes + name.length - length, spec->suffixes[i], length) == 0;
        struct text ident = {name.bytes, ends ? name.length - length : 0};
        if (ends && text_set_has(&index->idents, ident)) {
            return true;
        }
    }
    return false;
}

static bool check_listing(struct judge_context *context, const struct results_spec *spec, const char *directory,
                          const struct results_index *index)
{
    struct directory_listing listing;
    if (!directory_list(context->arena, directory, &listing, context->failure)) {
        return false;
    }
    for (size_t i = 0; i < listing.count; i++) {
        char *full = directory_join(context->arena, directory, listing.names[i]);
        if (!allowed(spec, index, listing.names[i]) || !file_is_regular(full) || path_is_link(full)) {
            return results_fail(context, spec->gate, text_of(full), "not a results file");
        }
    }
    return true;
}

static bool check_required(struct judge_context *context, const struct results_spec *spec, const char *directory,
                           const struct results_index *index)
{
    for (size_t i = 0; i < index->count; i++) {
        for (size_t j = 0; j < spec->required_count; j++) {
            struct text ident = index->entries[i].ident;
            if (!file_is_regular(results_path(context->arena, directory, ident, spec->suffixes[j]))) {
                struct buffer why;
                buffer_start(&why, context->arena);
                buffer_add_string(&why, "missing ");
                buffer_add_text(&why, ident);
                buffer_add_string(&why, spec->suffixes[j]);
                buffer_add_byte(&why, '\0');
                return results_fail(context, spec->gate, ident, why.bytes);
            }
        }
    }
    return true;
}

static bool index_missing(struct judge_context *context, const struct results_spec *spec, const char *directory)
{
    return results_fail(context, spec->gate, text_of(directory), "missing index.json");
}

static bool read_index(struct judge_context *context, const struct results_spec *spec, const char *directory,
                       struct results_index *index)
{
    struct json_value *document = NULL;
    char *path = directory_join(context->arena, directory, text_of(index_name));
    if (!directory_exists(directory)) {
        return results_fail(context, spec->gate, text_of(directory), "results path is not a directory");
    }
    if (!file_is_regular(path)) {
        return index_missing(context, spec, directory);
    }
    if (!results_json(context, path, spec->wrap_json, &document) || !index_hashable(context, document)) {
        return false;
    }
    if (spec->null_is_missing && document->kind == JSON_NULL) {
        return index_missing(context, spec, directory);
    }
    if (!index_valid(context, document, index)) {
        return results_fail(context, spec->gate, text_of(index_name), "must map distinct ids to target labels (label -> id)");
    }
    return true;
}

bool results_dir_load(struct judge_context *context, const struct results_spec *spec, const char *directory,
                      struct results_index *index)
{
    if (!read_index(context, spec, directory, index) || !check_listing(context, spec, directory, index) ||
        !check_required(context, spec, directory, index)) {
        return false;
    }
    qsort(index->entries, index->count, sizeof *index->entries, compare_entries);
    return true;
}
