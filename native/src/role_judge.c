#include "role_judge.h"

#include "contract_task.h"

bool role_judge_role(struct judge_context *context, size_t extra_frames, struct text *role)
{
    const char *path = NULL;
    struct json_value *table = NULL;
    struct contract_task task;
    if (!judge_path(context, "task", &path) || !judge_read_toml(context, path, extra_frames, &table) ||
        !contract_task_load(context->arena, table, &task, context->failure)) {
        return false;
    }
    *role = task.role;
    return true;
}

bool role_judge_not_applicable(struct judge_context *context, size_t extra_frames, bool *not_applicable)
{
    struct text role;
    if (!role_judge_role(context, extra_frames, &role)) {
        return false;
    }
    *not_applicable = text_is(role, "test-author");
    if (*not_applicable) {
        struct json_value *finding = judge_finding(context, "not-applicable", SEVERITY_INFO);
        json_put_literal(context->arena, finding, "role", json_string(context->arena, role));
        json_put_literal(context->arena, context->result->metadata, "role", json_string(context->arena, role));
    }
    return true;
}
