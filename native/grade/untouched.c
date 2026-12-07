#define _POSIX_C_SOURCE 200809L

#include "untouched.h"

#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "layout_text.h"
#include "sha256.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

enum entry_kind { ENTRY_OTHER, ENTRY_FILE, ENTRY_DIRECTORY };

struct entry_stamp {
    struct text path;
    enum entry_kind type;
    ino_t inode;
    struct timespec changed;
};

struct entry_stamps {
    struct entry_stamp *items;
    size_t count;
};

struct untouched_files {
    const char *root;
    struct text_set paths;
    struct text *hashes;
    struct entry_stamps entries;
};

struct entry_walk {
    const struct grading *grading;
    const char *root;
    struct buffer found;
};

static const char *entry_place(struct arena *arena, const char *root, struct text path)
{
    return path.length == 0 ? root : directory_join(arena, root, path);
}

static enum entry_kind entry_kind_of(mode_t mode)
{
    if (S_ISREG(mode)) {
        return ENTRY_FILE;
    }
    return S_ISDIR(mode) ? ENTRY_DIRECTORY : ENTRY_OTHER;
}

static bool stamp_entry(struct entry_walk *walk, struct text path, struct stat *status)
{
    struct arena *arena = walk->grading->arena;
    const char *place = entry_place(arena, walk->root, path);
    if (lstat(place, status) != 0) {
        return file_os_error(arena, errno, place, walk->grading->failure);
    }
    struct entry_stamp stamp = {path, entry_kind_of(status->st_mode), status->st_ino, status->st_ctim};
    buffer_add(&walk->found, (const char *)&stamp, sizeof stamp);
    return true;
}

static bool walk_entry(struct entry_walk *walk, struct text path)
{
    struct arena *arena = walk->grading->arena;
    struct stat status;
    struct directory_listing listing;
    if (!stamp_entry(walk, path, &status)) {
        return false;
    }
    if (!S_ISDIR(status.st_mode)) {
        return true;
    }
    bool listed = directory_list(arena, entry_place(arena, walk->root, path), &listing, walk->grading->failure);
    for (size_t i = 0; listed && i < listing.count; i++) {
        listed = walk_entry(walk, layout_join(arena, path, listing.names[i]));
    }
    return listed;
}

static bool list_entries(const struct grading *grading, const char *root, struct entry_stamps *entries)
{
    struct entry_walk walk = {.grading = grading, .root = root};
    buffer_start(&walk.found, grading->arena);
    if (!walk_entry(&walk, text_of(""))) {
        return false;
    }
    entries->items = (struct entry_stamp *)(void *)walk.found.bytes;
    entries->count = walk.found.length / sizeof *entries->items;
    return true;
}

static struct text_set paths_on_disk(struct arena *arena, const struct json_value *manifest)
{
    struct text *paths = arena_allocate(arena, (manifest->count + 1) * sizeof *paths);
    struct text_set set;
    size_t count = 0;
    for (size_t i = 0; i < manifest->count; i++) {
        struct text path = manifest->members[i].key;
        paths[count] = path;
        count += memchr(path.bytes, '\\', path.length) == NULL ? 1 : 0;
    }
    text_set_build(arena, paths, count, &set);
    return set;
}

bool untouched_record(const struct grading *grading, const struct assembled_tree *tree, struct untouched_files **files)
{
    struct arena *arena = grading->arena;
    struct untouched_files *made = arena_allocate(arena, sizeof *made);
    made->root = directory_join(arena, grading_path(grading, tree->name), grading->options.cell);
    made->paths = paths_on_disk(arena, tree->product);
    made->hashes = arena_allocate(arena, (made->paths.count + 1) * sizeof *made->hashes);
    for (size_t i = 0; i < made->paths.count; i++) {
        made->hashes[i] = json_get(tree->product, made->paths.items[i])->string;
    }
    *files = made;
    return list_entries(grading, made->root, &made->entries);
}

static bool refuse(const struct grading *grading, const struct untouched_files *files, struct text path)
{
    struct buffer message;
    buffer_start(&message, grading->arena);
    buffer_add_string(&message, "the grade wrote into the product's directory ");
    buffer_add_string(&message, files->root);
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, path.length == 0 ? text_of(".") : path);
    return failure_raise(grading->failure, "InternalError", buffer_text(&message));
}

static bool same_stamp(const struct entry_stamp *before, const struct entry_stamp *after)
{
    return text_equal(before->path, after->path) && before->inode == after->inode &&
           before->changed.tv_sec == after->changed.tv_sec && before->changed.tv_nsec == after->changed.tv_nsec;
}

static size_t first_change(const struct entry_stamps *before, const struct entry_stamps *after)
{
    size_t shorter = before->count < after->count ? before->count : after->count;
    for (size_t i = 0; i < shorter; i++) {
        if (!same_stamp(&before->items[i], &after->items[i])) {
            return i;
        }
    }
    return before->count == after->count ? SIZE_MAX : shorter;
}

static struct text changed_path(const struct entry_stamps *before, const struct entry_stamps *after, size_t index)
{
    return index < before->count ? before->items[index].path : after->items[index].path;
}

static bool has_below(const struct untouched_files *files, struct text directory)
{
    bool found = directory.length == 0;
    for (size_t i = 0; !found && i < files->paths.count; i++) {
        struct text path = files->paths.items[i];
        found = path.length > directory.length && path.bytes[directory.length] == '/' && text_starts_with(path, directory);
    }
    return found;
}

static bool holds_its_bytes(struct arena *scratch, const struct untouched_files *files, struct text path)
{
    struct text data;
    struct failure ignored;
    failure_clear(&ignored);
    size_t index = text_set_position(&files->paths, path);
    return text_set_has(&files->paths, path) && file_read(scratch, directory_join(scratch, files->root, path), &data, &ignored) &&
           text_equal(sha256_text(scratch, data), files->hashes[index]);
}

static bool is_product_entry(struct arena *scratch, const struct untouched_files *files, const struct entry_stamp *entry)
{
    if (entry->type == ENTRY_DIRECTORY) {
        return has_below(files, entry->path);
    }
    return entry->type == ENTRY_FILE && holds_its_bytes(scratch, files, entry->path);
}

static size_t first_stranger(const struct untouched_files *files, const struct entry_stamps *entries, size_t *regular)
{
    struct arena scratch;
    size_t index = 0;
    *regular = 0;
    arena_open(&scratch);
    while (index < entries->count && is_product_entry(&scratch, files, &entries->items[index])) {
        *regular += entries->items[index].type == ENTRY_FILE ? 1 : 0;
        index++;
    }
    arena_close(&scratch);
    return index;
}

static struct text first_missing(struct arena *arena, const struct untouched_files *files, const struct entry_stamps *entries)
{
    struct text *found = arena_allocate(arena, (entries->count + 1) * sizeof *found);
    struct text_set present;
    size_t count = 0;
    for (size_t i = 0; i < entries->count; i++) {
        found[count] = entries->items[i].path;
        count += entries->items[i].type == ENTRY_FILE ? 1 : 0;
    }
    text_set_build(arena, found, count, &present);
    size_t index = 0;
    while (index < files->paths.count && text_set_has(&present, files->paths.items[index])) {
        index++;
    }
    return index < files->paths.count ? files->paths.items[index] : text_of("");
}

static bool shape_holds(const struct grading *grading, const struct untouched_files *files, const struct entry_stamps *entries)
{
    size_t regular = 0;
    size_t index = first_stranger(files, entries, &regular);
    if (index < entries->count) {
        return refuse(grading, files, entries->items[index].path);
    }
    return regular == files->paths.count || refuse(grading, files, first_missing(grading->arena, files, entries));
}

bool untouched_require(const struct grading *grading, const struct untouched_files *files)
{
    struct entry_stamps now;
    if (files == NULL) {
        return true;
    }
    if (!list_entries(grading, files->root, &now)) {
        return false;
    }
    size_t index = first_change(&files->entries, &now);
    return index == SIZE_MAX ? shape_holds(grading, files, &now) : refuse(grading, files, changed_path(&files->entries, &now, index));
}
