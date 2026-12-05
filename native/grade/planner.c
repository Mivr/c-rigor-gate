#include "planner.h"

#include "gates.h"

#include <string.h>

void planner_open(const struct grading *grading, const char *gate, struct planner *planner)
{
    memset(planner, 0, sizeof *planner);
    failure_clear(&planner->problem);
    planner->manifest = (struct manifest){text_of(gate), json_new(grading->arena, JSON_OBJECT)};
    planner->context.arena = grading->arena;
    planner->context.failure = &planner->problem;
    planner->context.manifest = &planner->manifest;
    planner->context.result = &planner->result;
    result_start(grading->arena, &planner->result, text_of(gate));
}

void planner_give(struct planner *planner, const char *role, const char *path)
{
    struct arena *arena = planner->context.arena;
    json_put_literal(arena, planner->manifest.inputs, role, path == NULL ? json_new(arena, JSON_NULL) : json_literal(arena, path));
}

void planner_give_common(const struct grading *grading, struct planner *planner)
{
    planner_give(planner, "task", grading->sources.task);
    planner_give(planner, "policy", grading_beside_product(grading, "policy.toml"));
    planner_give(planner, "gitfacts", grading_path(grading, "gitfacts"));
    planner_give(planner, "approvals", grading_path(grading, "approvals.resolved.json"));
    planner_give(planner, "perf", grading->options.perf);
    planner_give(planner, "witness", grading->options.witness);
}

bool planner_judge(const struct grading *grading, struct planner *planner, struct gate_result *result)
{
    const struct gate_spec *gate = gate_find(arena_copy(grading->arena, planner->manifest.gate.bytes, planner->manifest.gate.length));
    bool judged = gate->judge(&planner->context);
    *result = planner->result;
    return judged || failure_raise(grading->failure, planner->problem.kind, planner->problem.message);
}
