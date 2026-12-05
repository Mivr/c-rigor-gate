#include "decoupling_model.h"

#include "decoupling_buck.h"
#include "decoupling_scan.h"
#include "layout_text.h"
#include "pycheck.h"

#include <stdlib.h>
#include <string.h>

const size_t decoupling_no_target = (size_t)-1;

static const char *const library_kinds[] = {"c_library", "c_catalog", "c_embed", "c_enum"};

bool decoupling_is_generated(struct text kind)
{
    return pycheck_name_in(kind, (struct name_list){library_kinds + 1, 3});
}

bool decoupling_is_library(const struct decoupling_target *target)
{
    return pycheck_name_in(target->kind, (struct name_list){library_kinds, 4});
}

size_t decoupling_link_count(const struct decoupling_target *target)
{
    return target->deps.count + target->exported_deps.count;
}

struct text decoupling_dep(const struct decoupling_target *target, size_t index)
{
    return index < target->deps.count ? target->deps.items[index] : target->exported_deps.items[index - target->deps.count];
}

static int compare_label(const void *key, const void *item)
{
    return text_compare(*(const struct text *)key, ((const struct decoupling_target *)item)->label);
}

size_t decoupling_find(const struct decoupling_model *model, struct text label)
{
    const struct decoupling_target *found =
        model->count == 0 ? NULL : bsearch(&label, model->targets, model->count, sizeof *model->targets, compare_label);
    return found == NULL ? decoupling_no_target : (size_t)(found - model->targets);
}

static struct decoupling_file *file_of(const struct decoupling_model *model, struct text path)
{
    size_t position = text_set_position(&model->paths, path);
    return position == model->paths.count ? NULL : &model->files[position];
}

static bool read_text(struct decoupling_model *model, struct text path, struct decoupling_file *file)
{
    file->read = file->read || model->tree.read(model->tree.state, path, &file->text);
    return file->read;
}

bool decoupling_text(struct decoupling_model *model, struct text path, struct text *text)
{
    struct decoupling_file *file = file_of(model, path);
    *text = text_of("");
    if (file == NULL) {
        return true;
    }
    if (!read_text(model, path, file)) {
        return false;
    }
    *text = file->text;
    return true;
}

static size_t first_owner(const struct decoupling_model *model, struct text header)
{
    size_t low = 0;
    size_t high = model->owner_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(model->owners[middle].header, header) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

static bool candidate(const struct decoupling_model *model, struct text path, struct decoupling_include *found)
{
    size_t first = first_owner(model, path);
    size_t end = first;
    while (end < model->owner_count && text_equal(model->owners[end].header, path)) {
        end++;
    }
    size_t position = text_set_position(&model->paths, path);
    bool owned = end > first;
    if (!owned && position == model->paths.count) {
        return false;
    }
    *found = (struct decoupling_include){owned ? model->owners[first].header : model->paths.items[position], first, end - first};
    return true;
}

static void scan(struct decoupling_model *model, struct text path, struct decoupling_file *file)
{
    struct arena scratch;
    arena_open(&scratch);
    struct text directory = layout_dirname(path);
    struct text_list names = decoupling_includes(&scratch, &model->lexer, file->text);
    file->includes = arena_allocate(model->arena, (names.count + 1) * sizeof *file->includes);
    for (size_t i = 0; i < names.count; i++) {
        struct text beside = layout_normpath(&scratch, layout_join(&scratch, directory, names.items[i]));
        struct decoupling_include *found = &file->includes[file->include_count];
        bool known = candidate(model, beside, found) || candidate(model, layout_normpath(&scratch, names.items[i]), found);
        file->include_count += known ? 1 : 0;
    }
    arena_close(&scratch);
}

bool decoupling_includes_of(struct decoupling_model *model, struct text path, const struct decoupling_file **file)
{
    struct decoupling_file *found = file_of(model, path);
    *file = found;
    if (found == NULL) {
        return true;
    }
    if (!read_text(model, path, found)) {
        return false;
    }
    if (found->includes == NULL) {
        scan(model, path, found);
    }
    return true;
}

size_t decoupling_closure(struct decoupling_model *model, size_t target, const size_t **reached)
{
    size_t count = 1;
    model->visit++;
    model->visited[target] = model->visit;
    model->stack[0] = target;
    for (size_t next = 0; next < count; next++) {
        const struct decoupling_target *from = &model->targets[model->stack[next]];
        for (size_t i = 0; i < decoupling_link_count(from); i++) {
            size_t link = from->links[i];
            if (link != decoupling_no_target && model->visited[link] != model->visit) {
                model->visited[link] = model->visit;
                model->stack[count++] = link;
            }
        }
    }
    *reached = model->stack + 1;
    return count - 1;
}

static int compare_targets(const void *left, const void *right)
{
    return text_compare(((const struct decoupling_target *)left)->label, ((const struct decoupling_target *)right)->label);
}

static int compare_owners(const void *left, const void *right)
{
    const struct decoupling_owner *first = left;
    const struct decoupling_owner *second = right;
    int order = text_compare(first->header, second->header);
    return order != 0 ? order : (first->target > second->target) - (first->target < second->target);
}

static void add_links(struct decoupling_model *model, struct decoupling_target *target)
{
    size_t count = decoupling_link_count(target);
    target->links = arena_allocate(model->arena, (count + 1) * sizeof *target->links);
    for (size_t i = 0; i < count; i++) {
        target->links[i] = decoupling_find(model, decoupling_dep(target, i));
    }
}

static void add_owners(const struct decoupling_model *model, size_t index, struct buffer *owners)
{
    const struct decoupling_target *target = &model->targets[index];
    struct text name = text_after_last(target->label, ':');
    struct text generated = layout_join(model->arena, target->package, buffer_wrapped(model->arena, "", name, ".h"));
    bool made = decoupling_is_generated(target->kind);
    for (size_t i = 0; i < (made ? 1 : target->headers.count); i++) {
        struct decoupling_owner owner = {made ? generated : target->headers.items[i], index};
        buffer_add(owners, (const char *)&owner, sizeof owner);
    }
}

static void index_model(struct decoupling_model *model)
{
    struct buffer owners;
    buffer_start(&owners, model->arena);
    if (model->count > 0) {
        qsort(model->targets, model->count, sizeof *model->targets, compare_targets);
    }
    for (size_t i = 0; i < model->count; i++) {
        add_links(model, &model->targets[i]);
        add_owners(model, i, &owners);
    }
    model->owners = (struct decoupling_owner *)(void *)owners.bytes;
    model->owner_count = owners.length / sizeof *model->owners;
    if (model->owner_count > 0) {
        qsort(model->owners, model->owner_count, sizeof *model->owners, compare_owners);
    }
    model->visited = arena_allocate(model->arena, (model->count + 1) * sizeof *model->visited);
    model->stack = arena_allocate(model->arena, (model->count + 1) * sizeof *model->stack);
    memset(model->visited, 0, (model->count + 1) * sizeof *model->visited);
}

static bool refuse_repeat(const struct decoupling_model *model, const struct text *labels, const struct buck_files *builds,
                          const size_t *ends)
{
    size_t repeated = text_first_repeat(model->arena, labels, model->count);
    if (repeated == model->count) {
        return false;
    }
    size_t build = 0;
    while (ends[build] <= repeated) {
        build++;
    }
    struct buffer message;
    buffer_start(&message, model->arena);
    buffer_add_text(&message, builds->items[build].path);
    buffer_add_string(&message, ": second target ");
    buffer_add_text(&message, labels[repeated]);
    failure_clear(model->tree.failure);
    failure_raise(model->tree.failure, "InternalError", buffer_text(&message));
    return true;
}

static bool read_targets(struct decoupling_model *model)
{
    struct buck_files builds = decoupling_buck_files(model->arena, &model->tree.paths);
    size_t *ends = arena_allocate(model->arena, (builds.count + 1) * sizeof *ends);
    struct buffer targets;
    bool valid = true;
    buffer_start(&targets, model->arena);
    for (size_t i = 0; valid && i < builds.count; i++) {
        valid = decoupling_buck_targets(model->arena, &model->tree, &builds.items[i], &targets);
        model->tree.builds_read = true;
        ends[i] = targets.length / sizeof(struct decoupling_target);
    }
    model->targets = (struct decoupling_target *)(void *)targets.bytes;
    model->count = targets.length / sizeof(struct decoupling_target);
    struct text *labels = arena_allocate(model->arena, (model->count + 1) * sizeof *labels);
    for (size_t i = 0; i < model->count; i++) {
        model->targets[i].position = i;
        labels[i] = model->targets[i].label;
    }
    return !refuse_repeat(model, labels, &builds, ends) && valid;
}

bool decoupling_model_load(struct arena *arena, const struct decoupling_tree *tree, struct decoupling_model *model)
{
    memset(model, 0, sizeof *model);
    model->arena = arena;
    model->tree = *tree;
    model->tree.paths.items = arena_allocate(arena, (tree->paths.count + 1) * sizeof(struct text));
    if (tree->paths.count > 0) {
        memcpy(model->tree.paths.items, tree->paths.items, tree->paths.count * sizeof(struct text));
    }
    text_sort(model->tree.paths.items, tree->paths.count);
    text_set_build(arena, model->tree.paths.items, tree->paths.count, &model->paths);
    model->files = arena_allocate(arena, (model->paths.count + 1) * sizeof *model->files);
    memset(model->files, 0, (model->paths.count + 1) * sizeof *model->files);
    clex_build(arena, &model->lexer);
    if (!read_targets(model)) {
        return false;
    }
    index_model(model);
    return true;
}
