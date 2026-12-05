#include "witness_files.h"

#include "grade_policy.h"
#include "planner.h"
#include "product_files.h"
#include "pyrepr.h"
#include "role_judge.h"
#include "witness_scope.h"

static bool raise_planner(const struct grading *grading, const struct planner *planner)
{
    return failure_raise(grading->failure, planner->problem.kind, planner->problem.message);
}

static bool load_map(const struct grading *grading, struct impl_map *map)
{
    struct planner planner;
    struct json_value *document = NULL;
    const struct grade_policy_source source = {grading_beside_product(grading, "policy.toml"), 0};
    planner_open(grading, "witness-tests", &planner);
    return (grade_policy_load(&planner.context, source, &document) && witness_impl_map(&planner.context, document, map)) ||
           raise_planner(grading, &planner);
}

static bool is_impl(struct arena *arena, const struct impl_entry *entry, struct text path)
{
    struct path_parts parts = glob_split_path(arena, path);
    bool matches = false;
    for (size_t i = 0; i < entry->globs.count; i++) {
        matches = matches || glob_matches(&entry->globs.globs[i], parts);
    }
    return matches;
}

static bool refuse_file(const struct grading *grading, struct text path, size_t owners)
{
    struct buffer message;
    buffer_start(&message, grading->arena);
    buffer_add_string(&message, "witness file ");
    buffer_add_text(&message, path);
    buffer_add_string(&message, " matches the impl paths of ");
    buffer_add_unsigned(&message, owners);
    buffer_add_string(&message, " modules that the bundle lists, not exactly one");
    return failure_raise(grading->failure, "InternalError", buffer_text(&message));
}

static bool check_owner(const struct grading *grading, const struct impl_map *map, struct text path, bool *has_files)
{
    size_t owners = 0;
    size_t strangers = 0;
    for (size_t i = 0; i < map->count; i++) {
        if (is_impl(grading->arena, &map->items[i], path)) {
            bool listed = text_set_has(&grading->witness.modules, map->items[i].label);
            has_files[i] = has_files[i] || listed;
            owners += listed ? 1 : 0;
            strangers += listed ? 0 : 1;
        }
    }
    return (owners == 1 && strangers == 0) || refuse_file(grading, path, owners);
}

static bool check_modules(const struct grading *grading, const struct impl_map *map, const bool *has_files)
{
    for (size_t i = 0; i < grading->witness.modules.count; i++) {
        struct text label = grading->witness.modules.items[i];
        const struct impl_entry *entry = witness_impl_find(map, label);
        if (entry == NULL) {
            return grading_refuse(grading, "witness bundle lists modules without impl paths: ", label);
        }
        if (!has_files[entry - map->items]) {
            return grading_refuse(grading, "witness bundle lists modules with no files: ", label);
        }
    }
    return true;
}

static bool check_product(const struct grading *grading)
{
    struct buffer message;
    if (text_equal(grading->witness.product, grading->product.name)) {
        return true;
    }
    buffer_start(&message, grading->arena);
    buffer_add_string(&message, "witness bundle is for product ");
    pyrepr_text(&message, grading->witness.product);
    buffer_add_string(&message, ", not ");
    pyrepr_text(&message, grading->product.name);
    return failure_raise(grading->failure, "InternalError", buffer_text(&message));
}

static bool check_bundle(const struct grading *grading)
{
    struct impl_map map;
    if (!load_map(grading, &map) || !check_product(grading)) {
        return false;
    }
    bool *has_files = arena_allocate(grading->arena, (map.count + 1) * sizeof *has_files);
    for (size_t i = 0; i < map.count; i++) {
        has_files[i] = false;
    }
    for (size_t i = 0; i < grading->witness.files.count; i++) {
        if (!check_owner(grading, &map, grading->witness.files.items[i].path, has_files)) {
            return false;
        }
    }
    return check_modules(grading, &map, has_files);
}

bool witness_files_read_role(struct grading *grading)
{
    struct planner planner;
    struct text role;
    planner_open(grading, "witness-tests", &planner);
    planner_give(&planner, "task", grading->sources.task);
    if (!role_judge_role(&planner.context, 0, &role)) {
        return raise_planner(grading, &planner);
    }
    grading->is_test_author = text_is(role, "test-author");
    return true;
}

bool witness_files_check(const struct grading *grading)
{
    if (grading->is_test_author && product_files_find(grading, "expected-tests.previous.json") == NULL) {
        return grading_refuse(grading, "role test-author needs expected-tests.previous.json next to product.toml", text_of(""));
    }
    return grading->options.witness == NULL || check_bundle(grading);
}

static struct text_set matching(const struct grading *grading, const struct impl_map *map, const struct text_set *judged, struct text_set paths)
{
    struct text_set found = {arena_allocate(grading->arena, (paths.count + 1) * sizeof *found.items), 0};
    for (size_t i = 0; i < paths.count; i++) {
        bool is_wanted = false;
        for (size_t j = 0; !is_wanted && j < judged->count; j++) {
            const struct impl_entry *entry = witness_impl_find(map, judged->items[j]);
            is_wanted = entry != NULL && is_impl(grading->arena, entry, paths.items[i]);
        }
        found.items[found.count] = paths.items[i];
        found.count += is_wanted ? 1 : 0;
    }
    return found;
}

static struct text_set paths_of(struct arena *arena, const struct json_value *manifest)
{
    struct text *paths = arena_allocate(arena, (manifest->count + 1) * sizeof *paths);
    struct text_set set;
    for (size_t i = 0; i < manifest->count; i++) {
        paths[i] = manifest->members[i].key;
    }
    text_set_build(arena, paths, manifest->count, &set);
    return set;
}

static struct text_set bundle_paths(const struct grading *grading)
{
    const struct bundle_files *files = &grading->witness.files;
    struct text *paths = arena_allocate(grading->arena, (files->count + 1) * sizeof *paths);
    struct text_set set;
    for (size_t i = 0; i < files->count; i++) {
        paths[i] = files->items[i].path;
    }
    text_set_build(grading->arena, paths, files->count, &set);
    return set;
}

bool witness_files_overlay(const struct grading *grading, const struct assembled_tree *head, const struct text_set *judged, struct tree_overlay *overlay)
{
    struct impl_map map;
    if (!load_map(grading, &map)) {
        return false;
    }
    overlay->replaced = matching(grading, &map, judged, paths_of(grading->arena, head->product));
    struct text_set added = matching(grading, &map, judged, bundle_paths(grading));
    overlay->files = (struct bundle_files){arena_allocate(grading->arena, (added.count + 1) * sizeof *overlay->files.items), added.count};
    for (size_t i = 0; i < added.count; i++) {
        overlay->files.items[i] = *bundle_find(&grading->witness.files, added.items[i]);
    }
    return true;
}

static bool is_same(const struct text_set *paths, const struct text_set *others, const struct json_value *files, const struct json_value *other_files)
{
    bool same = paths->count > 0 && paths->count == others->count;
    for (size_t i = 0; same && i < paths->count; i++) {
        same = text_equal(paths->items[i], others->items[i]) &&
               text_equal(json_get(files, paths->items[i])->string, json_get(other_files, others->items[i])->string);
    }
    return same;
}

bool witness_files_same(const struct grading *grading, const struct witness_trees *trees, const struct text_set *judged, struct text_set *same)
{
    const struct json_value *head = trees->head->product;
    const struct json_value *witness = trees->witness->product;
    struct impl_map map;
    if (!load_map(grading, &map)) {
        return false;
    }
    *same = (struct text_set){arena_allocate(grading->arena, (judged->count + 1) * sizeof *same->items), 0};
    for (size_t i = 0; i < judged->count; i++) {
        const struct text_set one = {&judged->items[i], 1};
        struct text_set ours = matching(grading, &map, &one, paths_of(grading->arena, head));
        struct text_set theirs = matching(grading, &map, &one, paths_of(grading->arena, witness));
        same->items[same->count] = judged->items[i];
        same->count += is_same(&ours, &theirs, head, witness) ? 1 : 0;
    }
    return true;
}
