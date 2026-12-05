#include "tests_judge.h"

#include "test_ids.h"
#include "tests_gate.h"

static bool load_previous(struct judge_context *context, struct text_set *previous, const struct text_set **chosen)
{
    const struct json_value *value = json_get_literal(context->manifest->inputs, "previous");
    const char *path = NULL;
    *chosen = NULL;
    if (value == NULL || value->kind == JSON_NULL) {
        return true;
    }
    *chosen = previous;
    return judge_path(context, "previous", &path) && test_ids_load(context, path, previous);
}

bool tests_judge(struct judge_context *context)
{
    struct text_set expected;
    struct text_set previous;
    struct results_files files;
    struct approval_set approvals;
    struct tests_inputs inputs = {&expected, NULL, &files, &approvals, false};
    const char *path = NULL;
    if (!tests_gate_presence_only(context, 1, &inputs.presence_only) || !judge_path(context, "expected", &path) ||
        !test_ids_load(context, path, &expected) || !load_previous(context, &previous, &inputs.previous)) {
        return false;
    }
    if (!judge_path(context, "results", &path) || !results_parse_directory(context->arena, path, &files, context->failure) ||
        !tests_gate_load_approvals(context, &approvals)) {
        return false;
    }
    return tests_gate_judge(context, &inputs);
}
