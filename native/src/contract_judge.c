#include "contract_judge.h"

#include "approval_names.h"
#include "buffer.h"
#include "contract_task.h"
#include "gitfacts.h"
#include "repo_path.h"

#include <stdint.h>

static const char *const plain_modes[] = {"100644", "100755", "000000"};

struct checked_path {
    struct text raw;
    struct text shown;
    struct path_parts parts;
};

static struct json_value *path_finding(struct judge_context *context, const char *rule, const struct checked_path *path)
{
    struct json_value *finding = judge_finding(context, rule, SEVERITY_ERROR);
    json_put_literal(context->arena, finding, "path", json_string(context->arena, path->shown));
    return finding;
}

static bool is_plain_mode(const struct json_value *mode)
{
    for (size_t i = 0; i < sizeof plain_modes / sizeof plain_modes[0]; i++) {
        if (json_is_string(mode, plain_modes[i])) {
            return true;
        }
    }
    return false;
}

static bool require_text(struct judge_context *context, const char *name, const struct json_value *mode)
{
    if (mode->kind != JSON_STRING) {
        struct buffer message;
        buffer_start(&message, context->arena);
        buffer_add_string(&message, "gitfacts.json: ");
        buffer_add_string(&message, name);
        buffer_add_string(&message, " of a change must be a string, got ");
        buffer_add_string(&message, json_kind_name(mode));
        return judge_internal_error(context, buffer_text(&message));
    }
    return true;
}

static void check_unusual(const struct json_value *mode, const struct json_value **unusual)
{
    if (*unusual == NULL && !is_plain_mode(mode)) {
        *unusual = mode;
    }
}

static bool mode_findings(struct judge_context *context, const struct git_change *change, const struct checked_path *path)
{
    const struct json_value *unusual = NULL;
    if (!require_text(context, "old_mode", change->old_mode) || !require_text(context, "new_mode", change->new_mode)) {
        return false;
    }
    if (json_is_string(change->old_mode, "120000") || json_is_string(change->new_mode, "120000")) {
        path_finding(context, "symlink", path);
        return true;
    }
    if (json_is_string(change->old_mode, "160000") || json_is_string(change->new_mode, "160000")) {
        path_finding(context, "submodule", path);
        return true;
    }
    check_unusual(change->old_mode, &unusual);
    check_unusual(change->new_mode, &unusual);
    if (unusual != NULL) {
        struct json_value *finding = path_finding(context, "unsupported-mode", path);
        json_put_literal(context->arena, finding, "mode", (struct json_value *)(uintptr_t)unusual);
    }
    return true;
}

static void glob_findings(struct judge_context *context, const struct contract_task *task, const struct checked_path *path)
{
    bool allowed = false;
    for (size_t i = 0; i < task->allowed.count && !allowed; i++) {
        allowed = glob_matches(&task->allowed.globs[i], path->parts);
    }
    if (!allowed) {
        path_finding(context, "outside-allowed", path);
    }
    for (size_t i = 0; i < task->protected_globs.count; i++) {
        if (glob_matches(&task->protected_globs.globs[i], path->parts)) {
            struct json_value *finding = path_finding(context, "protected", path);
            json_put_literal(context->arena, finding, "pattern", json_string(context->arena, task->protected_globs.globs[i].pattern));
        }
    }
}

static bool change_findings(struct judge_context *context, const struct contract_task *task, const struct git_change *change)
{
    struct checked_path path = {change->path, repo_path_display(context->arena, change->path), {NULL, 0}};
    const char *reason = repo_path_unsafe_reason(change->path);
    if (reason != NULL) {
        struct json_value *finding = path_finding(context, "bad-path", &path);
        json_put_literal(context->arena, finding, "reason", json_literal(context->arena, reason));
        return true;
    }
    path.parts = glob_split_path(context->arena, change->path);
    if (!mode_findings(context, change, &path)) {
        return false;
    }
    glob_findings(context, task, &path);
    return true;
}

static void count_findings(struct judge_context *context, const struct contract_task *task, size_t changed_count)
{
    const struct json_value *limit = task->max_files;
    bool over = limit != NULL && limit->digits.length == 0 && (unsigned long long)changed_count > (unsigned long long)limit->integer;
    if (!over) {
        return;
    }
    struct json_value *finding = judge_finding(context, "too-many-files", SEVERITY_ERROR);
    json_put_literal(context->arena, finding, "count", json_integer(context->arena, (long long)changed_count));
    json_put_literal(context->arena, finding, "max", task->max_files);
}

static void add_metadata(struct judge_context *context, const struct contract_task *task, const struct gitfacts *facts)
{
    struct json_value *metadata = context->result->metadata;
    json_put_literal(context->arena, metadata, "contract_id", json_string(context->arena, task->contract_id));
    json_put_literal(context->arena, metadata, "merge_base", json_get_literal(facts->document, "merge_base"));
    json_put_literal(context->arena, metadata, "head", json_get_literal(facts->document, "head"));
    json_put_literal(context->arena, metadata, "changed_paths", json_integer(context->arena, (long long)facts->changed_count));
}

bool contract_judge(struct judge_context *context)
{
    const char *task_path = NULL;
    const char *facts_path = NULL;
    struct json_value *table = NULL;
    struct contract_task task;
    struct gitfacts facts;
    if (!judge_path(context, "task", &task_path) || !judge_read_toml(context, task_path, 0, &table) ||
        !contract_task_load(context->arena, table, &task, context->failure) ||
        !judge_path(context, "gitfacts", &facts_path) || !gitfacts_load(context->arena, facts_path, &facts, context->failure)) {
        return false;
    }
    for (size_t i = 0; i < facts.changed_count; i++) {
        if (!change_findings(context, &task, &facts.changed[i])) {
            return false;
        }
    }
    count_findings(context, &task, facts.changed_count);
    approval_names_findings(context, facts.tree, facts.tree_count);
    add_metadata(context, &task, &facts);
    return true;
}
