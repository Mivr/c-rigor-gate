#include "decoupling_run.h"

#include <stdlib.h>
#include <string.h>

struct package_module {
    struct text package;
    size_t target;
};

struct test_walk {
    struct decoupling_run *run;
    struct package_module *modules;
    size_t count;
    size_t *bound;
    size_t binding;
    size_t bound_first;
};

static int compare_modules(const void *left, const void *right)
{
    const struct package_module *first = left;
    const struct package_module *second = right;
    int order = text_compare(first->package, second->package);
    return order != 0 ? order : (first->target > second->target) - (first->target < second->target);
}

static void list_modules(struct test_walk *walk)
{
    const struct decoupling_run *run = walk->run;
    walk->modules = arena_allocate(run->context->arena, (run->head.count + 1) * sizeof *walk->modules);
    for (size_t i = 0; i < run->head.count; i++) {
        if ((run->traits[i] & TRAIT_MODULE) != 0) {
            walk->modules[walk->count++] = (struct package_module){run->head.targets[i].package, i};
        }
    }
    if (walk->count > 0) {
        qsort(walk->modules, walk->count, sizeof *walk->modules, compare_modules);
    }
}

static size_t first_module(const struct test_walk *walk, struct text package)
{
    size_t low = 0;
    size_t high = walk->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(walk->modules[middle].package, package) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < walk->count && text_equal(walk->modules[low].package, package) ? low : walk->count;
}

static void bind_package(struct test_walk *walk, size_t first)
{
    struct text package = walk->modules[first].package;
    if (walk->bound_first == first) {
        return;
    }
    walk->bound_first = first;
    walk->binding++;
    for (size_t i = first; i < walk->count && text_equal(walk->modules[i].package, package); i++) {
        size_t module = walk->modules[i].target;
        const size_t *reached = NULL;
        bool composition = (walk->run->traits[module] & TRAIT_COMPOSITION) != 0;
        size_t count = composition ? decoupling_closure(&walk->run->head, module, &reached) : 0;
        walk->bound[module] = walk->binding;
        for (size_t j = 0; j < count; j++) {
            walk->bound[reached[j]] = walk->binding;
        }
    }
}

static struct decoupling_violation plain(struct text label)
{
    struct decoupling_violation violation = {label, NULL, {"", 0}, NULL, NULL, NULL, {"", 0}, 0};
    return violation;
}

static void judge_links(struct test_walk *walk, size_t test)
{
    struct decoupling_run *run = walk->run;
    const struct decoupling_target *targets = run->head.targets;
    const size_t *reached = NULL;
    size_t count = decoupling_closure(&run->head, test, &reached);
    for (size_t i = 0; i < count; i++) {
        unsigned wanted = TRAIT_MODULE | TRAIT_RESTRICTED;
        if (walk->bound[reached[i]] == walk->binding || (run->traits[reached[i]] & wanted) != wanted) {
            continue;
        }
        struct decoupling_violation violation = {targets[test].label, " -> ", targets[reached[i]].label, "module", NULL, NULL, {"", 0}, 0};
        decoupling_violate(run, DECOUPLING_TEST_LINKS, &violation);
    }
}

static void judge_test(struct test_walk *walk, size_t test)
{
    struct decoupling_run *run = walk->run;
    struct text label = run->head.targets[test].label;
    size_t first = first_module(walk, run->head.targets[test].package);
    enum decoupling_level level = first == walk->count ? LEVEL_UNLEVELED : LEVEL_UNIT;
    if (decoupling_is_in(&run->config, DECOUPLING_SIMULATION, label)) {
        level = LEVEL_SIMULATION;
    } else if (decoupling_is_in(&run->config, DECOUPLING_INTEGRATION, label)) {
        level = LEVEL_INTEGRATION;
    }
    run->levels[level]++;
    if (level == LEVEL_UNLEVELED) {
        struct decoupling_violation violation = plain(label);
        decoupling_violate(run, DECOUPLING_UNLEVELED, &violation);
    } else if (level == LEVEL_UNIT) {
        bind_package(walk, first);
        judge_links(walk, test);
    }
}

static void judge_library(struct decoupling_run *run, size_t index)
{
    const struct decoupling_target *target = &run->head.targets[index];
    if (decoupling_is_library(target) && (run->traits[index] & TRAIT_MODULE) != 0 &&
        (decoupling_is_in(&run->config, DECOUPLING_INTEGRATION, target->label) ||
         decoupling_is_in(&run->config, DECOUPLING_SIMULATION, target->label))) {
        struct decoupling_violation violation = plain(target->label);
        decoupling_violate(run, DECOUPLING_LIBRARY_IN_TESTS, &violation);
    }
}

void decoupling_judge_tests(struct decoupling_run *run)
{
    size_t count = run->head.count;
    struct test_walk walk = {run, NULL, 0, arena_allocate(run->context->arena, (count + 1) * sizeof(size_t)), 0, (size_t)-1};
    memset(walk.bound, 0, (count + 1) * sizeof *walk.bound);
    list_modules(&walk);
    for (size_t i = 0; i < count; i++) {
        judge_library(run, i);
        if (text_is(run->head.targets[i].kind, "c_test")) {
            judge_test(&walk, i);
        }
    }
}
