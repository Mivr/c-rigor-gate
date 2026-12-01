#include "judge_optional.h"

const char *judge_optional_path(struct judge_context *context, const char *role)
{
    const char *path = NULL;
    const struct json_value *value = json_get_literal(context->manifest->inputs, role);
    if (value != NULL && value->kind == JSON_STRING && !judge_path(context, role, &path)) {
        return NULL;
    }
    return path;
}

bool judge_plan_key(struct judge_context *context, const struct json_value *plan, const char *key, const struct json_value **value)
{
    struct json_value *found = NULL;
    if (!pyaccess_key(judge_access(context), plan, key, &found)) {
        return false;
    }
    *value = found;
    return true;
}
