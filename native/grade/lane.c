#include "lane.h"

#include "clone_gate.h"
#include "file_io.h"
#include "grade_run.h"
#include "inputs.h"
#include "json_write.h"
#include "later.h"
#include "mutants_judge.h"
#include "packages.h"
#include "pyrepr.h"
#include "toolchain.h"
#include "untouched.h"

static bool refuse_findings(const struct grading *grading, const struct json_value *findings)
{
    struct json_value *errors = json_new(grading->arena, JSON_ARRAY);
    struct buffer text;
    buffer_start(&text, grading->arena);
    for (size_t i = 0; i < findings->count; i++) {
        if (!json_is_string(json_get_literal(findings->items[i], "severity"), "info")) {
            json_append(grading->arena, errors, findings->items[i]);
        }
    }
    pyrepr_value(&text, errors);
    return errors->count == 0 || grading_refuse(grading, "assembling the tree: ", buffer_text(&text));
}

static bool assemble(struct lane *lane)
{
    struct assembled_tree *tree = &lane->grade.head;
    tree->name = "tree";
    return assemble_tree(lane->grade.grading, NULL, tree) && refuse_findings(lane->grade.grading, tree->findings) &&
           untouched_record(lane->grade.grading, tree, &lane->grade.files[0]);
}

static bool refuse_broken(const struct grading *grading, const struct json_value *broken)
{
    struct buffer message;
    if (broken == NULL || broken->kind != JSON_OBJECT) {
        return grading_refuse(grading, "Buck2 does not say what of the product does not load", text_of(""));
    }
    buffer_start(&message, grading->arena);
    for (size_t i = 0; i < broken->count; i++) {
        buffer_add_string(&message, i > 0 ? "\n" : "");
        buffer_add_text(&message, broken->members[i].key);
        buffer_add_string(&message, ": ");
        pystr_value(&message, broken->members[i].value);
    }
    return grading_refuse(grading, "the product does not load: ", buffer_text(&message));
}

static bool require_read(const struct grading *grading)
{
    const struct json_value *left = grading->left_to_judges;
    return left->count == 0 || failure_raise(grading->failure, "InternalError", left->members[0].value->string);
}

static bool prepare_tree(struct lane *lane)
{
    const struct grading *grading = lane->grade.grading;
    return inputs_write_programs(grading, "tree") && later_write_perf(&lane->grade) && require_read(grading) &&
           toolchain_require_verified(grading, "tree");
}

static bool read_layout(struct lane *lane)
{
    struct grade *grade = &lane->grade;
    const struct grading *grading = grade->grading;
    struct stage_answer *answer = &grade->answers[STAGE_FIRST];
    const struct stage stage = {"lane_layout", "tree", json_new(grading->arena, JSON_OBJECT), NULL, 0};
    if (!prepare_tree(lane) || !stage_run(grading, &stage, answer)) {
        return false;
    }
    const struct json_value *broken = json_get_literal(answer->document, "broken");
    if (broken == NULL || broken->kind != JSON_OBJECT || broken->count > 0) {
        return refuse_broken(grading, broken);
    }
    grade->layout = json_get_literal(answer->document, "layout");
    bool is_layout = grade->layout != NULL && grade->layout->kind == JSON_OBJECT;
    return is_layout ? grade_run_set_apart(grade) && require_read(grading) : grading_refuse(grading, "Buck2 answered without a layout", text_of(""));
}

static bool write_plan(struct lane *lane, const char **path)
{
    const struct grading *grading = lane->grade.grading;
    struct text bytes;
    lane->plan = json_new(grading->arena, JSON_OBJECT);
    json_put_literal(grading->arena, lane->plan, "layout", lane->grade.layout);
    json_put_text(grading->arena, lane->plan, "product_cell", grading->options.cell);
    *path = grading_path(grading, "judges/lane.plan.json");
    return json_canonical_bytes(grading->arena, lane->plan, &bytes, grading->failure) &&
           file_write_atomic(grading->arena, *path, bytes, grading->failure);
}

static const struct planned_module *find_module(const struct planned_modules *modules, struct text label)
{
    for (size_t i = 0; i < modules->count; i++) {
        if (text_equal(modules->items[i].label, label)) {
            return &modules->items[i];
        }
    }
    return NULL;
}

static void add_name(struct buffer *names, struct text name)
{
    buffer_add_string(names, names->length > 0 ? ", " : "");
    buffer_add_text(names, name);
}

static bool refuse_missing(const struct grading *grading, struct buffer *missing, const struct planned_modules *planned)
{
    struct buffer known;
    buffer_start(&known, grading->arena);
    for (size_t i = 0; i < planned->count; i++) {
        add_name(&known, planned->items[i].label);
    }
    buffer_add_string(missing, "; known: ");
    buffer_add_text(missing, known.length > 0 ? buffer_text(&known) : text_of("none"));
    return grading_refuse(grading, "not a mutated module (a library with sources and tests) of the product: ", buffer_text(missing));
}

static bool choose(struct lane *lane, const struct planned_modules *planned)
{
    const struct grading *grading = lane->grade.grading;
    struct buffer missing;
    buffer_start(&missing, grading->arena);
    lane->modules.items = arena_allocate(grading->arena, (lane->wanted.count + 1) * sizeof *lane->modules.items);
    for (size_t i = 0; i < lane->wanted.count; i++) {
        const struct planned_module *module = find_module(planned, lane->wanted.items[i]);
        if (module == NULL) {
            add_name(&missing, lane->wanted.items[i]);
        } else if (find_module(&lane->modules, module->label) != NULL) {
            return grading_refuse(grading, "asked for twice: ", module->label);
        } else {
            lane->modules.items[lane->modules.count++] = *module;
        }
    }
    return missing.length == 0 || refuse_missing(grading, &missing, planned);
}

static bool choose_modules(struct lane *lane)
{
    const struct grading *grading = lane->grade.grading;
    struct planner planner;
    struct planned_modules planned;
    const char *plan = NULL;
    if (!write_plan(lane, &plan)) {
        return false;
    }
    planner_open(grading, "mutants", &planner);
    planner_give_common(grading, &planner);
    planner_give(&planner, "plan", plan);
    if (!mutants_planned(&planner.context, &planned)) {
        return failure_raise(grading->failure, planner.problem.kind, planner.problem.message);
    }
    return choose(lane, &planned);
}

static bool build(struct lane *lane)
{
    struct grade *grade = &lane->grade;
    const struct grading *grading = grade->grading;
    const struct stage stage = {"lane_mutants", "tree", json_new(grading->arena, JSON_OBJECT), NULL, 0};
    return packages_write_mutants(grading, "tree", &lane->modules, &grade->mutants_package) &&
           stage_run(grading, &stage, &grade->answers[STAGE_LATER]);
}

bool lane_measure(struct lane *lane)
{
    return clone_gate_take_head(lane->grade.grading) && assemble(lane) && read_layout(lane) && choose_modules(lane) && build(lane);
}
