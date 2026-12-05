#include "base_locks.h"

#include "buffer.h"
#include "catalog_run.h"
#include "file_io.h"
#include "json_write.h"
#include "product_files.h"

#include <string.h>

enum { LOCK_LIMIT = 1048576, SIZE_DIGITS = 8, DECIMAL = 10 };

static const char locks_name[] = "base_locks.json";

struct base_reader {
    const struct grading *grading;
    const struct git *git;
    struct text merge_base;
};

struct base_entry {
    struct text mode;
    struct text type;
    struct text object;
    struct text size;
    struct text path;
};

static bool refuse_lock(const struct grading *grading, const char *why, struct text lock)
{
    struct buffer message;
    buffer_start(&message, grading->arena);
    buffer_add_string(&message, "the merge-base lock ");
    buffer_add_text(&message, lock);
    buffer_add_string(&message, why);
    return failure_raise(grading->failure, "InternalError", buffer_text(&message));
}

static bool next_field(struct text *rest, char end, struct text *field)
{
    const char *found = rest->length == 0 ? NULL : memchr(rest->bytes, end, rest->length);
    if (found == NULL) {
        return false;
    }
    *field = (struct text){rest->bytes, (size_t)(found - rest->bytes)};
    rest->bytes = found + 1;
    rest->length -= field->length + 1;
    return true;
}

static bool read_entry(struct text listing, struct base_entry *entry)
{
    struct text rest = listing;
    struct text size;
    bool read = next_field(&rest, ' ', &entry->mode) && next_field(&rest, ' ', &entry->type) && next_field(&rest, ' ', &entry->object) &&
                next_field(&rest, '\t', &size) && next_field(&rest, '\0', &entry->path);
    while (size.length > 0 && size.bytes[0] == ' ') {
        size.bytes++;
        size.length--;
    }
    entry->size = size;
    return read && rest.length == 0;
}

static bool is_size_within(struct text size)
{
    unsigned long long value = 0;
    bool digits = size.length > 0 && size.length <= SIZE_DIGITS;
    for (size_t i = 0; digits && i < size.length; i++) {
        digits = size.bytes[i] >= '0' && size.bytes[i] <= '9';
        value = value * DECIMAL + (unsigned long long)(size.bytes[i] - '0');
    }
    return digits && value <= LOCK_LIMIT;
}

static bool is_file(const struct base_entry *entry)
{
    bool regular = text_is(entry->mode, "100644") || text_is(entry->mode, "100755");
    return regular && text_is(entry->type, "blob");
}

static bool lock_entry(const struct base_reader *reader, struct text lock, struct base_entry *entry)
{
    const struct grading *grading = reader->grading;
    struct text words[] = {text_of("ls-tree"), text_of("-z"), text_of("-l"), text_of("--full-tree"), reader->merge_base, text_of("--"), lock};
    struct text listing;
    entry->path = (struct text){NULL, 0};
    if (!git_output(reader->git, (struct git_words){words, sizeof words / sizeof words[0]}, &listing)) {
        return false;
    }
    return listing.length == 0 || (read_entry(listing, entry) && text_equal(entry->path, lock)) ||
           refuse_lock(grading, " has an odd listing at the merge base", lock);
}

static bool lock_value(const struct grading *grading, const struct git *git, const struct base_entry *entry, struct json_value **value)
{
    struct text words[] = {text_of("cat-file"), text_of("blob"), entry->object};
    struct text data;
    *value = json_new(grading->arena, JSON_NULL);
    if (entry->path.bytes == NULL || !is_file(entry)) {
        return true;
    }
    if (!is_size_within(entry->size)) {
        return refuse_lock(grading, " is larger than 1 MiB at the merge base", entry->path);
    }
    if (!git_output(git, (struct git_words){words, sizeof words / sizeof words[0]}, &data)) {
        return false;
    }
    *value = json_string(grading->arena, data);
    return true;
}

static bool read_locks(const struct base_reader *reader, struct json_value *locks)
{
    const struct grading *grading = reader->grading;
    struct judge_context *context = arena_allocate(grading->arena, sizeof *context);
    struct catalog_list list;
    *context = (struct judge_context){.arena = grading->arena, .failure = grading->failure};
    if (!catalog_list_read(context, product_files_find(grading, "catalogs.toml"), &list)) {
        return false;
    }
    for (size_t i = 0; i < list.count; i++) {
        struct base_entry entry;
        struct json_value *value = NULL;
        if (!lock_entry(reader, list.items[i].lock, &entry) || !lock_value(grading, reader->git, &entry, &value)) {
            return false;
        }
        json_set(grading->arena, locks, list.items[i].lock, value);
    }
    return true;
}

const char *base_locks_path(const struct grading *grading)
{
    return product_files_find(grading, "catalogs.toml") == NULL ? NULL : grading_path(grading, locks_name);
}

bool base_locks_write(const struct grading *grading, const struct git *git, struct text merge_base)
{
    struct json_value *document = json_new(grading->arena, JSON_OBJECT);
    struct json_value *locks = json_new(grading->arena, JSON_OBJECT);
    const struct base_reader reader = {grading, git, merge_base};
    struct buffer out;
    if (base_locks_path(grading) == NULL) {
        return true;
    }
    json_put_literal(grading->arena, document, "schema", json_integer(grading->arena, 1));
    json_put_literal(grading->arena, document, "locks", locks);
    buffer_start(&out, grading->arena);
    return read_locks(&reader, locks) && json_write_canonical(&out, document, grading->failure) &&
           file_write_atomic(grading->arena, base_locks_path(grading), buffer_text(&out), grading->failure);
}
