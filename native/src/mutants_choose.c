#include "mutants_choose.h"

#include "buffer.h"
#include "mutants_links.h"
#include "pyrepr.h"
#include "pyvalue.h"
#include "sha256.h"
#include "utf8.h"

#include <stdlib.h>
#include <string.h>

enum { DIGEST_PREFIX = 8, PERF_SUFFIX_LENGTH = 5 };

static const char perf_package[] = "//gate-perf:";

struct chooser {
    struct judge_context *context;
    const struct plan_inputs *inputs;
    struct perf_targets targets;
    struct test_index tests;
    struct link_graph graph;
};

static bool is_word(unsigned long code_point)
{
    return (code_point >= '0' && code_point <= '9') || (code_point >= 'A' && code_point <= 'Z') ||
           (code_point >= 'a' && code_point <= 'z') || code_point == '_';
}

struct text mutants_target_label(struct arena *arena, struct text label)
{
    struct buffer target;
    struct buffer digest;
    buffer_start(&target, arena);
    buffer_start(&digest, arena);
    buffer_add_string(&target, "//gate-mutants:m_");
    size_t offset = 0;
    while (offset < label.length && label.bytes[offset] == '/') {
        offset++;
    }
    while (offset < label.length) {
        size_t length = 1;
        unsigned long code_point = utf8_decode(label, offset, &length);
        buffer_add_byte(&target, is_word(code_point) ? label.bytes[offset] : '_');
        offset += length;
    }
    sha256_hex(&digest, label);
    buffer_add_byte(&target, '_');
    buffer_add(&target, digest.bytes, DIGEST_PREFIX);
    return buffer_text(&target);
}

static bool refuse_odd_labels(struct judge_context *context, const struct layout *layout)
{
    size_t total = layout->libs.members->count + layout->binaries.members->count;
    struct json_value **members = arena_allocate(context->arena, (total + 1) * sizeof *members);
    struct json_value *sorted = NULL;
    size_t count = 0;
    for (size_t i = 0; i < layout->libs.members->count; i++) {
        members[count++] = layout->libs.members->items[i];
    }
    for (size_t i = 0; i < layout->binaries.members->count; i++) {
        members[count++] = layout->binaries.members->items[i];
    }
    return pyset_sorted(judge_access(context), members, count, &sorted) &&
           pyaccess_no_attribute(judge_access(context), sorted->items[0], "startswith");
}

static bool only_strings(const struct layout_set *set)
{
    for (size_t i = 0; i < set->members->count; i++) {
        if (set->members->items[i]->kind != JSON_STRING) {
            return false;
        }
    }
    return true;
}

static struct json_value *label_finding(struct judge_context *context, const char *rule, struct text label)
{
    struct json_value *finding = judge_finding(context, rule, SEVERITY_ERROR);
    json_put_literal(context->arena, finding, "module", json_string(context->arena, label));
    return finding;
}

static bool unlisted_modules(struct judge_context *context, const struct plan_inputs *inputs)
{
    const struct layout *layout = inputs->layout;
    if (!only_strings(&layout->libs) || !only_strings(&layout->binaries)) {
        return refuse_odd_labels(context, layout);
    }
    struct text_set labels = text_set_join(context->arena, &layout->libs.strings, &layout->binaries.strings);
    for (size_t i = 0; i < labels.count; i++) {
        if (!text_set_has(inputs->listed, labels.items[i]) && !text_starts_with(labels.items[i], text_of(perf_package))) {
            label_finding(context, "module-not-in-policy", labels.items[i]);
        }
    }
    return true;
}

static bool tests_have_deps(struct judge_context *context, const struct layout *layout)
{
    struct pyset members;
    pyset_build(context->arena, layout->tests.members->items, layout->tests.members->count, &members);
    for (size_t i = 0; i < members.count; i++) {
        if (members.items[i]->kind != JSON_STRING || json_get(layout->deps, members.items[i]->string) == NULL) {
            struct buffer message;
            buffer_start(&message, context->arena);
            pyrepr_value(&message, members.items[i]);
            return failure_raise(context->failure, "KeyError", buffer_text(&message));
        }
    }
    return true;
}

static int compare_targets(const void *left, const void *right)
{
    const struct perf_target *first = left;
    const struct perf_target *second = right;
    int order = text_compare(first->module, second->module);
    return order != 0 ? order : text_compare(first->name, second->name);
}

static void sort_targets(struct chooser *chooser)
{
    const struct perf_targets *given = chooser->inputs->targets;
    size_t count = given != NULL ? given->count : 0;
    chooser->targets.items = arena_allocate(chooser->context->arena, (count + 1) * sizeof *chooser->targets.items);
    chooser->targets.count = count;
    if (count > 0) {
        memcpy(chooser->targets.items, given->items, count * sizeof *given->items);
        qsort(chooser->targets.items, count, sizeof *chooser->targets.items, compare_targets);
    }
}

static struct perf_targets targets_of(const struct chooser *chooser, struct text module)
{
    size_t low = 0;
    size_t high = chooser->targets.count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(chooser->targets.items[middle].module, module) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    struct perf_targets found = {chooser->targets.items + low, 0};
    while (low + found.count < chooser->targets.count && text_equal(found.items[found.count].module, module)) {
        found.count++;
    }
    return found;
}

static int compare_classes(const void *left, const void *right)
{
    return text_compare(((const struct perf_class *)left)->target, ((const struct perf_class *)right)->target);
}

static struct text_list known_targets(struct chooser *chooser, struct planned_module *module)
{
    struct arena *arena = chooser->context->arena;
    struct perf_targets targets = targets_of(chooser, module->label);
    struct text_list binaries = {arena_allocate(arena, (targets.count + 1) * sizeof *binaries.items), 0};
    module->perf = arena_allocate(arena, (targets.count + 1) * sizeof *module->perf);
    for (size_t i = 0; i < targets.count; i++) {
        struct text label = targets.items[i].label;
        struct text binary = {label.bytes, label.length - PERF_SUFFIX_LENGTH};
        if (text_set_has(&chooser->inputs->layout->binaries.strings, binary)) {
            binaries.items[binaries.count++] = binary;
            module->perf[module->perf_count++] = (struct perf_class){label, targets.items[i].cost_class};
        } else {
            struct json_value *finding = label_finding(chooser->context, "perf-target-unknown", module->label);
            json_put_literal(arena, finding, "target", json_string(arena, label));
        }
    }
    qsort(module->perf, module->perf_count, sizeof *module->perf, compare_classes);
    return binaries;
}

static bool has_package(struct judge_context *context, struct text label)
{
    return memchr(label.bytes, ':', label.length) != NULL ||
           failure_raise(context->failure, "ValueError", text_of("substring not found"));
}

static bool own_tests(struct chooser *chooser, struct text label, struct link_roots *roots, bool *tested)
{
    struct arena *arena = chooser->context->arena;
    struct text_list direct = mutants_plan_direct_tests(arena, &chooser->tests, label);
    for (size_t i = 0; i < direct.count; i++) {
        if (!has_package(chooser->context, direct.items[i]) || !has_package(chooser->context, label)) {
            return false;
        }
    }
    roots->tests = mutants_plan_own_tests(arena, chooser->inputs->layout, &chooser->tests, label);
    *tested = roots->tests.count > 0;
    if (!*tested) {
        struct json_value *finding = label_finding(chooser->context, "module-without-tests", label);
        json_put_literal(arena, finding, "foreign_tests", json_integer(arena, (long long)direct.count));
    }
    return true;
}

static bool choose_module(struct chooser *chooser, struct text label, struct planned_module *module, bool *chosen)
{
    struct arena *arena = chooser->context->arena;
    struct link_roots roots = {label, {NULL, 0}, {NULL, 0}};
    struct json_value *unresolved = NULL;
    memset(module, 0, sizeof *module);
    module->label = label;
    if (!own_tests(chooser, label, &roots, chosen) || !*chosen) {
        return !chooser->context->failure->raised;
    }
    roots.binaries = known_targets(chooser, module);
    if (!mutants_links_unresolved(&chooser->graph, &roots, &unresolved)) {
        return false;
    }
    for (size_t i = 0; i < unresolved->count; i++) {
        json_put_literal(arena, label_finding(chooser->context, "unresolved-link-dep", label), "dep", unresolved->items[i]);
    }
    *chosen = unresolved->count == 0;
    module->target = mutants_target_label(arena, label);
    module->tests = roots.tests;
    module->deps = mutants_links_order(&chooser->graph);
    return true;
}

static bool choose_modules(struct chooser *chooser, const struct text_set *wanted, struct planned_modules *modules)
{
    const struct layout *layout = chooser->inputs->layout;
    if (!tests_have_deps(chooser->context, layout)) {
        return false;
    }
    chooser->tests = mutants_plan_test_index(chooser->context->arena, layout);
    mutants_links_start(chooser->context, layout, &chooser->graph);
    sort_targets(chooser);
    for (size_t i = 0; i < wanted->count; i++) {
        bool chosen = false;
        if (!choose_module(chooser, wanted->items[i], &modules->items[modules->count], &chosen)) {
            return false;
        }
        modules->count += chosen ? 1 : 0;
    }
    return true;
}

bool mutants_choose(struct judge_context *context, const struct plan_inputs *inputs, struct planned_modules *modules)
{
    struct chooser *chooser = arena_allocate(context->arena, sizeof *chooser);
    memset(chooser, 0, sizeof *chooser);
    chooser->context = context;
    chooser->inputs = inputs;
    if (!unlisted_modules(context, inputs)) {
        return false;
    }
    struct text_set wanted = mutants_plan_mutated(context->arena, inputs->layout, inputs->listed);
    modules->items = arena_allocate(context->arena, (wanted.count + 1) * sizeof *modules->items);
    modules->count = 0;
    if (wanted.count == 0) {
        judge_finding(context, "no-mutated-modules", SEVERITY_ERROR);
        return true;
    }
    return choose_modules(chooser, &wanted, modules);
}
