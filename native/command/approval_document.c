#include "approval_document.h"

#include "git_run.h"
#include "json_read.h"
#include "pycheck.h"

static const char *const kinds[] = {
    "suppression", "test-removal", "ratchet", "equivalent-mutant", "witness-equivalent-mutant", "catalog-removal", "catalog-move",
};
static const char *const document_keys[] = {"kind", "scope", "reason", "repo_sha"};

bool approval_document_is_kind(const struct json_value *value)
{
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        if (json_is_string(value, kinds[i])) {
            return true;
        }
    }
    return false;
}

static bool has_text(const struct json_value *document, const char *key)
{
    const struct json_value *value = json_get_literal(document, key);
    return value->kind == JSON_STRING && value->string.length > 0;
}

static bool is_approval(const struct json_value *document)
{
    if (!pycheck_exact_keys(document, (struct name_list){document_keys, sizeof document_keys / sizeof document_keys[0]})) {
        return false;
    }
    const struct json_value *commit = json_get_literal(document, "repo_sha");
    return approval_document_is_kind(json_get_literal(document, "kind")) && has_text(document, "scope") &&
           has_text(document, "reason") && commit->kind == JSON_STRING && git_is_commit_id(commit->string);
}

bool approval_document_parse(struct signing signing, struct text data, struct json_value **document)
{
    struct failure problem;
    failure_clear(&problem);
    *document = NULL;
    struct json_value *parsed = NULL;
    if (!json_parse(signing.arena, data, &parsed, &problem)) {
        return failure_is_value_error(&problem) || failure_raise(signing.failure, problem.kind, problem.message);
    }
    if (is_approval(parsed)) {
        *document = parsed;
    }
    return true;
}

struct json_value *approval_document_resolved(struct arena *arena, struct json_value *valid, struct json_value *problems)
{
    struct json_value *document = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, document, "error", json_new(arena, JSON_NULL));
    json_put_literal(arena, document, "problems", problems);
    json_put_literal(arena, document, "valid", valid);
    return document;
}

struct json_value *approval_document_error(struct arena *arena, struct text error)
{
    struct json_value *document = approval_document_resolved(arena, json_new(arena, JSON_ARRAY), json_new(arena, JSON_ARRAY));
    json_get_literal(document, "error")->kind = JSON_STRING;
    json_get_literal(document, "error")->string = error;
    return document;
}
