#include "history_frozen.h"

#include "decoupling_iface.h"

#include <string.h>

struct merge_base {
    const struct history_frozen *frozen;
    const struct gitfacts_blobs *blobs;
};

static bool is_build_file(struct text path)
{
    return text_is(text_after_last(path, '/'), "BUCK");
}

bool history_frozen_list(struct history_frozen *frozen, struct text commit, const struct history_layout *layout)
{
    struct arena *arena = frozen->git->arena;
    struct git_entries entries;
    frozen->listing = json_new(arena, JSON_OBJECT);
    if (!git_list_tree(frozen->git, commit, &entries)) {
        return false;
    }
    for (size_t i = 0; i < entries.count; i++) {
        if (history_layout_copies(arena, layout, &entries.items[i])) {
            json_set(arena, frozen->listing, entries.items[i].path, json_string(arena, entries.items[i].blob));
        }
    }
    return true;
}

void history_frozen_want(const struct history_frozen *frozen, struct list *wanted)
{
    for (size_t i = 0; i < frozen->listing->count; i++) {
        if (is_build_file(frozen->listing->members[i].key)) {
            list_add_text(frozen->git->arena, wanted, frozen->listing->members[i].value->string);
        }
    }
}

static bool read_build_file(void *state, struct text path, struct text *bytes)
{
    const struct merge_base *base = state;
    size_t position = text_set_position(&base->blobs->names, json_get(base->frozen->listing, path)->string);
    *bytes = base->blobs->contents[position];
    return true;
}

static struct text_list listed_paths(const struct history_frozen *frozen)
{
    const struct json_value *listing = frozen->listing;
    struct text_list paths = {arena_allocate(frozen->git->arena, (listing->count + 1) * sizeof *paths.items), listing->count};
    for (size_t i = 0; i < listing->count; i++) {
        paths.items[i] = listing->members[i].key;
    }
    return paths;
}

static bool load_model(const struct history_frozen *frozen, const struct gitfacts_blobs *blobs, struct decoupling_model *model)
{
    struct merge_base base = {frozen, blobs};
    const struct decoupling_tree tree = {listed_paths(frozen), read_build_file, &base, frozen->git->failure, 0, false};
    return decoupling_model_load(frozen->git->arena, &tree, model);
}

static void add_file(const struct history_frozen *frozen, struct text path, struct json_value *files)
{
    struct json_value *blob = json_get(frozen->listing, path);
    if (blob != NULL) {
        json_set(frozen->git->arena, files, path, blob);
    }
}

static struct json_value *frozen_headers(const struct history_frozen *frozen, const struct decoupling_model *model)
{
    struct json_value *headers = json_new(frozen->git->arena, JSON_OBJECT);
    struct decoupling_modules modules = decoupling_frozen_modules(model, frozen->config);
    for (size_t i = 0; i < modules.count; i++) {
        const struct text_list *listed = &model->targets[modules.targets[i]].headers;
        for (size_t j = 0; j < listed->count; j++) {
            if (!is_build_file(listed->items[j])) {
                add_file(frozen, listed->items[j], headers);
            }
        }
    }
    return headers;
}

static void add_build_files(const struct history_frozen *frozen, const struct decoupling_model *model, struct json_value *files)
{
    for (size_t i = 0; i < model->paths.count; i++) {
        if (is_build_file(model->paths.items[i])) {
            add_file(frozen, model->paths.items[i], files);
        }
    }
}

static struct text_set blob_names(struct arena *arena, const struct json_value *files)
{
    struct text *blobs = arena_allocate(arena, (files->count + 1) * sizeof *blobs);
    struct text_set names;
    for (size_t i = 0; i < files->count; i++) {
        blobs[i] = files->members[i].value->string;
    }
    text_set_build(arena, blobs, files->count, &names);
    return names;
}

static struct gitfacts_blobs join_blobs(struct arena *arena, const struct gitfacts_blobs *old, const struct gitfacts_blobs *more)
{
    struct gitfacts_blobs joined = {text_set_join(arena, &old->names, &more->names), NULL};
    joined.contents = arena_allocate(arena, (joined.names.count + 1) * sizeof *joined.contents);
    for (size_t i = 0; i < joined.names.count; i++) {
        struct text name = joined.names.items[i];
        size_t position = text_set_position(&more->names, name);
        joined.contents[i] = position < more->names.count ? more->contents[position] : old->contents[text_set_position(&old->names, name)];
    }
    return joined;
}

static bool add_blobs(const struct git *git, const struct json_value *files, struct gitfacts_blobs *blobs)
{
    struct gitfacts_blobs more = {blob_names(git->arena, files), NULL};
    if (more.names.count == 0) {
        return true;
    }
    more.contents = arena_allocate(git->arena, more.names.count * sizeof *more.contents);
    if (!git_read_blobs(git, more.names.items, more.names.count, more.contents)) {
        return false;
    }
    *blobs = join_blobs(git->arena, blobs, &more);
    return true;
}

static struct json_value *path_array(struct arena *arena, const struct text_set *paths)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < paths->count; i++) {
        json_append(arena, array, json_string(arena, paths->items[i]));
    }
    return array;
}

static bool keep_error(const struct git *git, struct json_value *document)
{
    if (strcmp(git->failure->kind, "InternalError") != 0) {
        return false;
    }
    json_put_literal(git->arena, document, "error", json_string(git->arena, git->failure->message));
    failure_clear(git->failure);
    return true;
}

bool history_frozen_read(const struct history_frozen *frozen, struct gitfacts_blobs *blobs, struct json_value **model)
{
    struct arena *arena = frozen->git->arena;
    struct decoupling_model *base = arena_allocate(arena, sizeof *base);
    *model = json_new(arena, JSON_OBJECT);
    if (!load_model(frozen, blobs, base)) {
        return keep_error(frozen->git, *model);
    }
    struct json_value *files = frozen_headers(frozen, base);
    if (!add_blobs(frozen->git, files, blobs)) {
        return false;
    }
    add_build_files(frozen, base, files);
    json_put_literal(arena, *model, "paths", path_array(arena, &base->paths));
    json_put_literal(arena, *model, "files", files);
    return true;
}
