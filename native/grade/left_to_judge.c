#include "left_to_judge.h"

void left_to_judge_note(const struct grading *grading, const char *gate, const struct failure *problem)
{
    json_set_literal(grading->arena, grading->left_to_judges, gate, json_string(grading->arena, problem->message));
}

bool left_to_judge_confirm(const struct grading *grading, const char *gate, const struct gate_result *result)
{
    const struct json_value *problem = json_get_literal(grading->left_to_judges, gate);
    struct buffer message;
    if (problem == NULL || !result_passes(result)) {
        return true;
    }
    buffer_start(&message, grading->arena);
    buffer_add_string(&message, gate);
    buffer_add_string(&message, " passes over what the driver could not read: ");
    buffer_add_text(&message, problem->string);
    return failure_raise(grading->failure, "InternalError", buffer_text(&message));
}
