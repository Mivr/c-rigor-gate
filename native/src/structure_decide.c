#include "structure_decide.h"

#include <string.h>

size_t structure_graded_index(const struct structure_model *model, struct text label)
{
    size_t low = 0;
    size_t high = model->graded_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = text_compare(model->graded[middle]->label, label);
        if (order == 0) {
            return middle;
        }
        low = order < 0 ? middle + 1 : low;
        high = order < 0 ? high : middle;
    }
    return model->graded_count;
}

static bool reads_platform(const struct structure *structure)
{
    for (size_t i = 0; i < structure->unit_count; i++) {
        for (size_t j = 0; j < structure->units[i].gate_file_count; j++) {
            if (text_is(structure->units[i].gate_files[j], "rt/platform.h")) {
                return true;
            }
        }
    }
    return false;
}

static bool closure_reads_platform(const struct structure_model *model, size_t root, size_t *seen, size_t *work)
{
    size_t count = 0;
    work[count++] = root;
    seen[root] = root + 1;
    while (count > 0) {
        const struct structure *structure = model->graded[work[--count]];
        if (reads_platform(structure)) {
            return true;
        }
        for (size_t i = 0; i < structure->deps.count; i++) {
            size_t dep = structure_graded_index(model, structure->deps.items[i]);
            if (dep < model->graded_count && seen[dep] != root + 1) {
                seen[dep] = root + 1;
                work[count++] = dep;
            }
        }
    }
    return false;
}

void structure_platform_findings(struct structure_model *model)
{
    size_t *seen = arena_allocate(model->arena, (model->graded_count + 1) * sizeof *seen);
    size_t *work = arena_allocate(model->arena, (model->graded_count + 1) * sizeof *work);
    memset(seen, 0, (model->graded_count + 1) * sizeof *seen);
    for (size_t i = 0; i < model->graded_count; i++) {
        if (text_is(model->graded[i]->kind, "c_binary") && !closure_reads_platform(model, i, seen, work)) {
            struct json_value *finding = structure_finding(model, "platform-asserts-missing", SEVERITY_ERROR);
            structure_put(model, finding, "module", model->graded[i]->label);
            structure_put(model, finding, "header", text_of("rt/platform.h"));
        }
    }
}

static void dep_findings(struct structure_model *model, const struct structure_set *set, const struct structure *structure, const struct text_set *trusted)
{
    for (size_t i = 0; i < structure->deps.count; i++) {
        struct text dep = structure->deps.items[i];
        if (structure_find(set, dep) == NULL && !text_set_has(trusted, dep) && !text_starts_with(dep, text_of("gate//"))) {
            struct json_value *finding = structure_finding(model, "missing-dep-facts", SEVERITY_ERROR);
            structure_put(model, finding, "module", structure->label);
            structure_put(model, finding, "dep", dep);
        }
    }
}

static void consistency_findings(struct structure_model *model, const struct structure_set *set, const struct structure_policy *policy)
{
    for (size_t i = 0; i < set->count; i++) {
        if (!text_set_has(&policy->listed, set->items[i].label)) {
            structure_put(model, structure_finding(model, "module-not-in-policy", SEVERITY_ERROR), "module", set->items[i].label);
        }
        dep_findings(model, set, &set->items[i], &policy->trusted);
    }
    for (size_t i = 0; i < policy->listed.count; i++) {
        struct text label = policy->listed.items[i];
        if (structure_find(set, label) == NULL && !text_set_has(&policy->trusted, label)) {
            structure_put(model, structure_finding(model, "policy-module-without-facts", SEVERITY_ERROR), "module", label);
        }
    }
}

bool structure_decide(struct structure_model *model, const struct structure_set *set, const struct structure_policy *policy)
{
    structure_build_model(model, set);
    consistency_findings(model, set, policy);
    structure_recursion_findings(model);
    if (!structure_function_findings(model)) {
        return false;
    }
    structure_file_findings(model);
    structure_test_findings(model, set);
    structure_build_sites(model);
    structure_build_taken(model);
    if (!structure_build_typing(model) || !structure_indirect_findings(model)) {
        return false;
    }
    structure_library_findings(model);
    structure_fallback_findings(model);
    structure_fact_findings(model, policy);
    structure_name_findings(model);
    structure_integer_findings(model);
    structure_link_findings(model);
    return true;
}
