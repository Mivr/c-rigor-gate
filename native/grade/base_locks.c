#include "base_locks.h"

#include "buffer.h"
#include "file_io.h"
#include "git_objects.h"
#include "json_write.h"
#include "product_files.h"

#include <string.h>

static const char locks_name[] = "base_locks.json";
static const char lock_start[] = "lock 1 ";
static const char tests_name[] = "tests";

static bool is_in_tests(struct text path)
{
    struct text rest = path;
    const char *slash = memchr(rest.bytes, '/', rest.length);
    while (slash != NULL) {
        size_t length = (size_t)(slash - rest.bytes);
        if (length == strlen(tests_name) && memcmp(rest.bytes, tests_name, length) == 0) {
            return true;
        }
        rest = (struct text){slash + 1, rest.length - length - 1};
        slash = memchr(rest.bytes, '/', rest.length);
    }
    return false;
}

static bool is_lock_file(const struct git_entry *entry)
{
    bool regular = text_is(entry->mode, "100644") || text_is(entry->mode, "100755");
    return regular && text_is(entry->kind, "blob") && text_ends_with(entry->path, text_of(".lock")) && !is_in_tests(entry->path);
}

static struct text lock_name(struct text text)
{
    size_t start = strlen(lock_start);
    size_t end = start;
    if (!text_starts_with(text, text_of(lock_start))) {
        return (struct text){NULL, 0};
    }
    while (end < text.length && text.bytes[end] != ' ' && text.bytes[end] != '\n') {
        end++;
    }
    return (struct text){text.bytes + start, end - start};
}

static void add_lock(const struct grading *grading, struct json_value *locks, struct text path, struct text text)
{
    struct json_value *lock = json_new(grading->arena, JSON_OBJECT);
    json_put_literal(grading->arena, lock, "name", json_string(grading->arena, lock_name(text)));
    json_put_literal(grading->arena, lock, "path", json_string(grading->arena, path));
    json_put_literal(grading->arena, lock, "text", json_string(grading->arena, text));
    json_append(grading->arena, locks, lock);
}

static size_t lock_files(const struct grading *grading, const struct git_entries *entries, struct text **blobs, struct text **paths)
{
    size_t count = 0;
    *blobs = arena_allocate(grading->arena, (entries->count + 1) * sizeof **blobs);
    *paths = arena_allocate(grading->arena, (entries->count + 1) * sizeof **paths);
    for (size_t i = 0; i < entries->count; i++) {
        if (is_lock_file(&entries->items[i])) {
            (*blobs)[count] = entries->items[i].blob;
            (*paths)[count++] = entries->items[i].path;
        }
    }
    return count;
}

static bool read_locks(const struct grading *grading, const struct git *git, struct text merge_base, struct json_value *locks)
{
    struct git_entries entries;
    struct text *blobs = NULL;
    struct text *paths = NULL;
    if (!git_list_tree(git, merge_base, &entries)) {
        return false;
    }
    size_t count = lock_files(grading, &entries, &blobs, &paths);
    struct text *texts = arena_allocate(grading->arena, (count + 1) * sizeof *texts);
    if (count > 0 && !git_read_blobs(git, blobs, count, texts)) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (lock_name(texts[i]).length > 0) {
            add_lock(grading, locks, paths[i], texts[i]);
        }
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
    struct json_value *locks = json_new(grading->arena, JSON_ARRAY);
    struct buffer out;
    if (base_locks_path(grading) == NULL) {
        return true;
    }
    json_put_literal(grading->arena, document, "schema", json_integer(grading->arena, 2));
    json_put_literal(grading->arena, document, "locks", locks);
    buffer_start(&out, grading->arena);
    return read_locks(grading, git, merge_base, locks) && json_write_canonical(&out, document, grading->failure) &&
           file_write_atomic(grading->arena, base_locks_path(grading), buffer_text(&out), grading->failure);
}
