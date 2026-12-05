#include "scopes_judge.h"

#include "scopes.h"

bool scopes_judge(struct judge_context *context)
{
    const struct json_value *scopes = json_get_literal(context->manifest->inputs, "scopes");
    const char *scopes_path = NULL;
    const char *modules_path = NULL;
    struct json_value *scope_document = NULL;
    struct json_value *modules_document = NULL;
    if (scopes == NULL || scopes->kind != JSON_STRING) {
        return scopes_check(context, NULL, NULL);
    }
    return judge_path(context, "scopes", &scopes_path) && judge_read_toml(context, scopes_path, 0, &scope_document) &&
           judge_path(context, "modules", &modules_path) && judge_read_json(context, modules_path, &modules_document) &&
           scopes_check(context, scope_document, modules_document);
}
