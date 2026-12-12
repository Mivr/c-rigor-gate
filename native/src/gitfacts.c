#include "gitfacts.h"

#include "buffer.h"
#include "directory.h"
#include "encode_problem.h"
#include "file_io.h"
#include "json_read.h"
#include "pyaccess.h"
#include "utf8.h"

#include <string.h>

static const char *const top_keys[] = {"version", "base", "head", "merge_base", "changed", "tree", "frozen"};
enum { TOP_KEY_COUNT = 7 };

static bool raise_internal(struct failure *failure, const char *message)
{
    return failure_raise(failure, "InternalError", text_of(message));
}

static bool refuse_unencodable(struct pyaccess access, struct text text, size_t start)
{
    size_t length = 1;
    size_t end = start;
    while (end < text.length && utf8_decode(text, end, &length) > 0xFF) {
        end += length;
    }
    struct encode_problem problem = {"latin-1", "ordinal not in range(256)", start, end};
    return encode_problem_raise(access.arena, text, problem, access.failure);
}

static bool raw_bytes(struct pyaccess access, const struct json_value *value, struct text *raw)
{
    if (value->kind != JSON_STRING) {
        return raise_internal(access.failure, "gitfacts.json: a byte string is not text");
    }
    struct buffer out;
    buffer_start(&out, access.arena);
    buffer_add(&out, "", 0);
    size_t offset = 0;
    while (offset < value->string.length) {
        size_t length = 1;
        unsigned long code_point = utf8_decode(value->string, offset, &length);
        if (code_point > 0xFF) {
            return refuse_unencodable(access, value->string, offset);
        }
        buffer_add_byte(&out, (char)(unsigned char)code_point);
        offset += length;
    }
    *raw = buffer_text(&out);
    return true;
}

static bool keyed_raw(struct pyaccess access, const struct json_value *entry, const char *key, struct text *raw)
{
    struct json_value *value = NULL;
    return pyaccess_key(access, entry, key, &value) && raw_bytes(access, value, raw);
}

static bool check_added(struct pyaccess access, const struct json_value *entry, struct git_change *change)
{
    struct json_value *added = NULL;
    const struct json_value *items = NULL;
    if (!pyaccess_key(access, entry, "added", &added) || !pyaccess_items(access, added, &items)) {
        return false;
    }
    change->added = arena_allocate(access.arena, (items->count + 1) * sizeof *change->added);
    for (change->added_count = 0; change->added_count < items->count; change->added_count++) {
        struct git_added *line = &change->added[change->added_count];
        struct json_value *text = NULL;
        if (!pyaccess_pair(access, items->items[change->added_count], &line->number, &text) ||
            !raw_bytes(access, text, &line->line)) {
            return false;
        }
    }
    return true;
}

static bool read_change(struct pyaccess access, const struct json_value *entry, struct git_change *change)
{
    struct json_value *ignored = NULL;
    return pyaccess_key(access, entry, "old_mode", &change->old_mode) &&
           pyaccess_key(access, entry, "new_mode", &change->new_mode) &&
           pyaccess_key(access, entry, "status", &change->status) && keyed_raw(access, entry, "path", &change->path) &&
           pyaccess_key(access, entry, "old_blob", &ignored) && pyaccess_key(access, entry, "new_blob", &change->new_blob) &&
           check_added(access, entry, change) && pyaccess_key(access, entry, "patch_error", &change->patch_error);
}

static bool read_tree_entry(struct pyaccess access, const struct json_value *entry, struct git_tree_entry *tree_entry)
{
    struct json_value *ignored = NULL;
    return pyaccess_key(access, entry, "mode", &tree_entry->mode) && pyaccess_key(access, entry, "kind", &ignored) &&
           pyaccess_key(access, entry, "blob", &tree_entry->blob) && keyed_raw(access, entry, "path", &tree_entry->path);
}

static bool read_changed(struct pyaccess access, struct gitfacts *facts)
{
    const struct json_value *changed = NULL;
    if (!pyaccess_items(access, json_get_literal(facts->document, "changed"), &changed)) {
        return false;
    }
    facts->changed = arena_allocate(access.arena, (changed->count + 1) * sizeof *facts->changed);
    for (facts->changed_count = 0; facts->changed_count < changed->count; facts->changed_count++) {
        if (!read_change(access, changed->items[facts->changed_count], &facts->changed[facts->changed_count])) {
            return false;
        }
    }
    return true;
}

static bool read_entries(struct pyaccess access, struct gitfacts *facts)
{
    const struct json_value *tree = NULL;
    if (!read_changed(access, facts) || !pyaccess_items(access, json_get_literal(facts->document, "tree"), &tree)) {
        return false;
    }
    facts->tree = arena_allocate(access.arena, (tree->count + 1) * sizeof *facts->tree);
    for (facts->tree_count = 0; facts->tree_count < tree->count; facts->tree_count++) {
        if (!read_tree_entry(access, tree->items[facts->tree_count], &facts->tree[facts->tree_count])) {
            return false;
        }
    }
    return true;
}

static bool is_version_document(const struct json_value *document)
{
    if (document->kind != JSON_OBJECT || document->count != TOP_KEY_COUNT) {
        return false;
    }
    for (size_t i = 0; i < TOP_KEY_COUNT; i++) {
        if (json_get_literal(document, top_keys[i]) == NULL) {
            return false;
        }
    }
    const struct json_value *version = json_get_literal(document, "version");
    return json_is_integer(version) && version->digits.length == 0 && version->integer == 1;
}

static bool wrap_entry_error(struct arena *arena, const struct failure *inner, struct failure *failure)
{
    if (strcmp(inner->kind, "InternalError") == 0) {
        return failure_raise(failure, inner->kind, inner->message);
    }
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "gitfacts.json: malformed entry: ");
    buffer_add_text(&message, inner->message);
    return failure_raise(failure, "InternalError", buffer_text(&message));
}

bool gitfacts_load(struct arena *arena, const char *directory, struct gitfacts *facts, struct failure *failure)
{
    struct buffer path;
    buffer_start(&path, arena);
    buffer_add_string(&path, directory);
    buffer_add_string(&path, directory[0] == '\0' || directory[strlen(directory) - 1] == '/' ? "" : "/");
    buffer_add_string(&path, "gitfacts.json");
    struct text bytes;
    facts->directory = directory;
    facts->blobs = NULL;
    return file_read(arena, path.bytes, &bytes, failure) && json_parse(arena, bytes, &facts->document, failure) &&
           gitfacts_from_document(arena, facts, failure);
}

bool gitfacts_from_document(struct arena *arena, struct gitfacts *facts, struct failure *failure)
{
    if (!is_version_document(facts->document)) {
        return raise_internal(failure, "gitfacts.json: not a version 1 document");
    }
    struct failure inner;
    failure_clear(&inner);
    struct pyaccess access = {arena, &inner};
    return read_entries(access, facts) || wrap_entry_error(arena, &inner, failure);
}

static bool no_blob(struct arena *arena, struct text blob, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "gitfacts holds no blob ");
    buffer_add_text(&message, blob);
    return failure_raise(failure, "InternalError", buffer_text(&message));
}

static bool blob_id_shape(struct text blob)
{
    for (size_t i = 0; i < blob.length; i++) {
        if (!((blob.bytes[i] >= '0' && blob.bytes[i] <= '9') || (blob.bytes[i] >= 'a' && blob.bytes[i] <= 'f'))) {
            return false;
        }
    }
    return blob.length == 40;
}

static bool not_a_string(struct arena *arena, const struct json_value *blob, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "expected string or bytes-like object, got '");
    buffer_add_string(&message, json_type_name(blob));
    buffer_add_byte(&message, '\'');
    return failure_raise(failure, "TypeError", buffer_text(&message));
}

static bool held_blob(struct pyaccess access, const struct gitfacts_blobs *blobs, struct text blob, struct text *bytes)
{
    size_t low = 0;
    size_t high = blobs->names.count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(blobs->names.items[middle], blob) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    if (low == blobs->names.count || !text_equal(blobs->names.items[low], blob)) {
        return no_blob(access.arena, blob, access.failure);
    }
    *bytes = blobs->contents[low];
    return true;
}

bool gitfacts_blob(struct pyaccess access, const struct gitfacts *facts, const struct json_value *blob, struct text *bytes)
{
    struct arena *arena = access.arena;
    struct failure *failure = access.failure;
    if (blob->kind != JSON_STRING) {
        return not_a_string(arena, blob, failure);
    }
    if (!blob_id_shape(blob->string)) {
        return no_blob(arena, blob->string, failure);
    }
    if (facts->blobs != NULL) {
        return held_blob(access, facts->blobs, blob->string, bytes);
    }
    const char *path = directory_join(arena, directory_join(arena, facts->directory, text_of("blobs")), blob->string);
    if (file_read(arena, path, bytes, failure)) {
        return true;
    }
    if (strcmp(failure->kind, "FileNotFoundError") != 0) {
        return false;
    }
    failure_clear(failure);
    return no_blob(arena, blob->string, failure);
}
