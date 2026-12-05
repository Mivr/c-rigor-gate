#include "layering_judge.h"

#include "buffer.h"
#include "layering_run.h"
#include "pycheck.h"
#include "policy.h"

struct layering_inputs {
    struct architecture architecture;
    struct facts_set facts;
    struct policy policy;
    struct third_party third;
    struct facts_split split;
    const char *paths[4];
};

static bool load_inputs(struct judge_context *context, struct layering_inputs *inputs)
{
    struct arena *arena = context->arena;
    struct layering_file contract = {inputs->paths[0], 1};
    return layering_load(arena, contract, &inputs->architecture, context->failure) &&
           judge_path(context, "facts", &inputs->paths[1]) &&
           facts_load_directory(arena, inputs->paths[1], &inputs->facts, context->failure) &&
           judge_path(context, "policy", &inputs->paths[2]) &&
           policy_load(arena, inputs->paths[2], &inputs->policy, context->failure) &&
           judge_path(context, "third_party", &inputs->paths[3]) &&
           third_party_load(arena, inputs->paths[3], &inputs->third, context->failure);
}

static bool is_test_only(const struct layering_run *run, const struct facts *module)
{
    return text_is(module->kind, "c_test") || layering_any(&run->architecture->testkit, module->label);
}

static bool layer_of(const struct layering_run *run, struct text label, struct text *layer, bool *found)
{
    const struct architecture *architecture = run->architecture;
    struct text *names = arena_allocate(run->context->arena, (architecture->layer_count + 1) * sizeof *names);
    size_t count = 0;
    for (size_t i = 0; i < architecture->layer_count; i++) {
        if (layering_any(&architecture->layers[i].modules, label)) {
            names[count++] = architecture->layers[i].name;
        }
    }
    *found = count > 0;
    *layer = count > 0 ? names[0] : text_of("");
    if (count < 2) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, run->context->arena);
    buffer_add_string(&message, "architecture: ");
    buffer_add_text(&message, label);
    buffer_add_string(&message, " is listed by two layers: ");
    pycheck_texts(&message, names, count);
    return judge_internal_error(run->context, buffer_text(&message));
}

static bool govern(struct layering_run *run)
{
    run->governed = arena_allocate(run->context->arena, (run->modules.count + 1) * sizeof *run->governed);
    run->layer_of = arena_allocate(run->context->arena, (run->modules.count + 1) * sizeof *run->layer_of);
    run->governed_count = 0;
    for (size_t i = 0; i < run->modules.count; i++) {
        const struct facts *module = run->modules.items[i];
        bool found = false;
        if (is_test_only(run, module)) {
            continue;
        }
        if (!layer_of(run, module->label, &run->layer_of[run->governed_count], &found)) {
            return false;
        }
        if (!found) {
            judge_target_finding(run->context, "ungoverned-module", module->label);
            continue;
        }
        run->governed[run->governed_count++] = module;
    }
    return true;
}

static size_t governed_index(const struct layering_run *run, struct text label)
{
    size_t index = 0;
    while (index < run->governed_count && !text_equal(run->governed[index]->label, label)) {
        index++;
    }
    return index;
}

static long long dep_findings(const struct layering_run *run, size_t source)
{
    const struct facts *module = run->governed[source];
    long long edges = 0;
    for (size_t i = 0; i < module->deps.count; i++) {
        struct text dep = module->deps.items[i];
        const struct facts *target = facts_list_find(&run->modules, dep);
        size_t index = governed_index(run, dep);
        edges += target != NULL ? 1 : 0;
        if (target != NULL && index < run->governed_count) {
            layering_edge_findings(run, source, index);
        } else if (target != NULL && is_test_only(run, target)) {
            struct json_value *finding = judge_target_finding(run->context, "undeclared-edge", module->label);
            json_put_literal(run->context->arena, finding, "dep", json_string(run->context->arena, dep));
            json_put_literal(run->context->arena, finding, "from_layer", json_string(run->context->arena, run->layer_of[source]));
            json_put_literal(run->context->arena, finding, "to_layer", json_literal(run->context->arena, "testkit"));
        }
    }
    return edges;
}

static void select_modules(struct layering_run *run, const struct layering_inputs *inputs)
{
    const struct facts_list *products = &inputs->split.products;
    run->modules.items = arena_allocate(run->context->arena, (products->count + 1) * sizeof *run->modules.items);
    run->modules.count = 0;
    for (size_t i = 0; i < products->count; i++) {
        if (!text_set_has(&inputs->policy.trusted, products->items[i]->label)) {
            run->modules.items[run->modules.count++] = products->items[i];
        }
    }
}

static bool judge_contract(struct judge_context *context, struct layering_inputs *inputs)
{
    struct layering_run *run = arena_allocate(context->arena, sizeof *run);
    struct layering_run first = {context, &inputs->architecture, {NULL, 0}, NULL, NULL, 0};
    *run = first;
    third_party_split_quietly(context->arena, &inputs->facts, &inputs->third, &inputs->split);
    select_modules(run, inputs);
    layering_stale_findings(run);
    if (!govern(run)) {
        return false;
    }
    long long edges = 0;
    for (size_t i = 0; i < run->governed_count; i++) {
        layering_os_findings(run, run->governed[i], run->layer_of[i]);
        edges += dep_findings(run, i);
    }
    struct json_value *metadata = context->result->metadata;
    json_put_literal(context->arena, metadata, "modules", json_integer(context->arena, (long long)run->governed_count));
    json_put_literal(context->arena, metadata, "edges", json_integer(context->arena, edges));
    return true;
}

bool layering_judge(struct judge_context *context)
{
    struct layering_inputs *inputs = arena_allocate(context->arena, sizeof *inputs);
    const struct json_value *architecture = json_get_literal(context->manifest->inputs, "architecture");
    if (architecture == NULL || architecture->kind != JSON_STRING) {
        judge_finding(context, "no-architecture", SEVERITY_INFO);
        return true;
    }
    return judge_path(context, "architecture", &inputs->paths[0]) && load_inputs(context, inputs) &&
           judge_contract(context, inputs);
}
