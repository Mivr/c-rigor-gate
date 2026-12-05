#include "decoupling_run.h"

#include <string.h>

enum dep_mark { MARK_INCLUDED = 1, MARK_PUBLIC = 2, MARK_EXPORTED = 4 };

struct dep_marks {
    struct decoupling_run *run;
    unsigned char *marks;
    size_t *marked;
    size_t count;
    size_t self;
    struct text_set wanted;
};

static void mark(struct dep_marks *marks, size_t target, enum dep_mark added)
{
    if (marks->marks[target] == 0) {
        marks->marked[marks->count++] = target;
    }
    marks->marks[target] = (unsigned char)(marks->marks[target] | added);
}

static void clear(struct dep_marks *marks)
{
    for (size_t i = 0; i < marks->count; i++) {
        marks->marks[marks->marked[i]] = 0;
    }
    marks->count = 0;
}

static bool mark_included(struct dep_marks *marks, struct text path, enum dep_mark added)
{
    struct decoupling_model *model = &marks->run->head;
    const struct decoupling_file *file = NULL;
    if (!decoupling_includes_of(model, path, &file)) {
        return false;
    }
    for (size_t i = 0; file != NULL && i < file->include_count; i++) {
        const struct decoupling_include *include = &file->includes[i];
        for (size_t j = 0; j < include->owner_count; j++) {
            size_t owner = model->owners[include->first_owner + j].target;
            if (owner != marks->self) {
                mark(marks, owner, added);
            }
        }
    }
    return true;
}

static bool mark_files(struct dep_marks *marks, const struct decoupling_target *target)
{
    for (size_t i = 0; i < target->srcs.count; i++) {
        if (!mark_included(marks, target->srcs.items[i], MARK_INCLUDED)) {
            return false;
        }
    }
    for (size_t i = 0; i < target->headers.count; i++) {
        struct text header = target->headers.items[i];
        if (!mark_included(marks, header, MARK_INCLUDED)) {
            return false;
        }
        if (!text_starts_with(header, target->private_prefix) && !mark_included(marks, header, MARK_PUBLIC)) {
            return false;
        }
    }
    return true;
}

static void dep_violation(const struct dep_marks *marks, enum decoupling_rule rule, struct text dep, const char *list)
{
    struct text target = marks->run->head.targets[marks->self].label;
    struct decoupling_violation violation = {target, " -> ", dep, "dep", "list", list, {"", 0}, 0};
    decoupling_violate(marks->run, rule, &violation);
}

static void judge_dep(const struct dep_marks *marks, const struct decoupling_target *target, size_t index)
{
    size_t link = target->links[index];
    bool exported = index >= target->deps.count;
    if (link == decoupling_no_target) {
        return;
    }
    struct text dep = decoupling_dep(target, index);
    bool used = (marks->marks[link] & MARK_INCLUDED) != 0 || decoupling_uses(marks->run, &marks->wanted, dep);
    if (!used) {
        dep_violation(marks, DECOUPLING_UNUSED_DEP, dep, exported ? "exported_deps" : "deps");
    } else if (exported && text_is(target->kind, "c_library") && (marks->marks[link] & MARK_PUBLIC) == 0) {
        dep_violation(marks, DECOUPLING_NEEDLESS_EXPORT, dep, NULL);
    }
}

static void judge_public(struct dep_marks *marks, const struct decoupling_target *target)
{
    for (size_t i = target->deps.count; i < decoupling_link_count(target); i++) {
        if (target->links[i] != decoupling_no_target) {
            mark(marks, target->links[i], MARK_EXPORTED);
        }
    }
    for (size_t i = 0; i < marks->count; i++) {
        if ((marks->marks[marks->marked[i]] & (MARK_PUBLIC | MARK_EXPORTED)) == MARK_PUBLIC) {
            dep_violation(marks, DECOUPLING_MISSING_EXPORT, marks->run->head.targets[marks->marked[i]].label, NULL);
        }
    }
}

static bool judge_target(struct dep_marks *marks, const struct decoupling_target *target)
{
    if (!mark_files(marks, target)) {
        return false;
    }
    marks->wanted = decoupling_wanted(marks->run, target);
    for (size_t i = 0; i < decoupling_link_count(target); i++) {
        judge_dep(marks, target, i);
    }
    if (text_is(target->kind, "c_library")) {
        judge_public(marks, target);
    }
    clear(marks);
    return true;
}

bool decoupling_judge_deps(struct decoupling_run *run)
{
    struct arena *arena = run->context->arena;
    size_t count = run->head.count;
    struct dep_marks marks = {run, arena_allocate(arena, count + 1), arena_allocate(arena, (count + 1) * sizeof(size_t)), 0, 0, {NULL, 0}};
    memset(marks.marks, 0, count + 1);
    for (size_t i = 0; i < count; i++) {
        marks.self = i;
        if (decoupling_is_judged(&run->head.targets[i]) && !judge_target(&marks, &run->head.targets[i])) {
            return false;
        }
    }
    return true;
}
