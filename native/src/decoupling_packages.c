#include "decoupling_buck.h"

#include "layout_text.h"

static bool is_build_file(struct text path)
{
    return text_is(text_after_last(path, '/'), "BUCK");
}

static size_t package_of(const struct text_set *packages, struct text path)
{
    for (size_t end = path.length; end > 1; end--) {
        struct text parent = {path.bytes, end - 1};
        if (path.bytes[end - 1] == '/' && text_set_has(packages, parent)) {
            return text_set_position(packages, parent);
        }
    }
    return text_set_has(packages, text_of("")) ? 0 : packages->count;
}

static struct text_list *files_by_package(struct arena *arena, const struct text_list *paths, const struct text_set *packages)
{
    struct text_list *lists = arena_allocate(arena, (packages->count + 1) * sizeof *lists);
    size_t *owners = arena_allocate(arena, (paths->count + 1) * sizeof *owners);
    for (size_t i = 0; i <= packages->count; i++) {
        lists[i] = (struct text_list){NULL, 0};
    }
    for (size_t i = 0; i < paths->count; i++) {
        owners[i] = package_of(packages, paths->items[i]);
        lists[owners[i]].count++;
    }
    for (size_t i = 0; i <= packages->count; i++) {
        lists[i].items = arena_allocate(arena, (lists[i].count + 1) * sizeof *lists[i].items);
        lists[i].count = 0;
    }
    for (size_t i = 0; i < paths->count; i++) {
        struct text path = paths->items[i];
        size_t skipped = owners[i] < packages->count && packages->items[owners[i]].length > 0 ? packages->items[owners[i]].length + 1 : 0;
        struct text_list *list = &lists[owners[i]];
        list->items[list->count++] = (struct text){path.bytes + skipped, path.length - skipped};
    }
    return lists;
}

struct buck_files decoupling_buck_files(struct arena *arena, const struct text_list *paths)
{
    struct buck_files found = {arena_allocate(arena, (paths->count + 1) * sizeof *found.items), 0};
    struct text *names = arena_allocate(arena, (paths->count + 1) * sizeof *names);
    struct text_set packages;
    for (size_t i = 0; i < paths->count; i++) {
        if (is_build_file(paths->items[i])) {
            names[found.count] = layout_dirname(paths->items[i]);
            found.items[found.count].path = paths->items[i];
            found.items[found.count].package = names[found.count];
            found.count++;
        }
    }
    text_set_build(arena, names, found.count, &packages);
    const struct text_list *lists = files_by_package(arena, paths, &packages);
    for (size_t i = 0; i < found.count; i++) {
        found.items[i].files = lists[text_set_position(&packages, found.items[i].package)];
    }
    return found;
}
