#include "build_judge.h"

#include "buffer.h"
#include "pyrepr.h"

struct outcome_rule {
    const char *outcome;
    const char *rule;
};

static const struct outcome_rule outcome_rules[] = {
    {"built", NULL}, {"failed", "build-failed"}, {"missing-output", "missing-output"}};
static const char *const modes[] = {"release", "san"};

static bool refuse_outcome(struct judge_context *context, const struct json_value *label, const struct json_value *outcome)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "odd build outcome for ");
    pystr_value(&message, label);
    buffer_add_string(&message, ": ");
    pyrepr_value(&message, outcome);
    return judge_internal_error(context, buffer_text(&message));
}

static void add_target_finding(struct judge_context *context, const char *rule, const char *mode, struct json_value *target)
{
    struct json_value *finding = judge_finding(context, rule, SEVERITY_ERROR);
    json_put_literal(context->arena, finding, "mode", json_literal(context->arena, mode));
    json_put_literal(context->arena, finding, "target", target);
}

static bool judge_outcome(struct judge_context *context, const char *mode, const struct json_value *item, size_t *found)
{
    struct json_value *label = NULL;
    struct json_value *outcome = NULL;
    if (!pyaccess_pair(judge_access(context), item, &label, &outcome)) {
        return false;
    }
    for (size_t i = 0; i < sizeof outcome_rules / sizeof outcome_rules[0]; i++) {
        if (json_is_string(outcome, outcome_rules[i].outcome) && outcome_rules[i].rule == NULL) {
            return true;
        }
        if (json_is_string(outcome, outcome_rules[i].outcome)) {
            add_target_finding(context, outcome_rules[i].rule, mode, label);
            *found += 1;
            return true;
        }
    }
    return refuse_outcome(context, label, outcome);
}

bool build_mode_findings(struct judge_context *context, const char *mode, const struct json_value *entry, size_t *found)
{
    struct pyaccess access = judge_access(context);
    struct json_value *outcomes = NULL;
    struct json_value *exit_code = NULL;
    const struct json_value *items = NULL;
    if (!pyaccess_key(access, entry, "outcomes", &outcomes) || !pyaccess_items(access, outcomes, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        if (!judge_outcome(context, mode, items->items[i], found)) {
            return false;
        }
    }
    if (!pyaccess_key(access, entry, "exit_code", &exit_code)) {
        return false;
    }
    if (*found == 0 && !json_number_equals(exit_code, 0)) {
        add_target_finding(context, "build-failed", mode, json_literal(context->arena, "*"));
        *found += 1;
    }
    return true;
}

static bool judge_mode(struct judge_context *context, const struct json_value *modes_table, const char *mode)
{
    struct json_value *entry = NULL;
    size_t found = 0;
    if (!pyaccess_key(judge_access(context), modes_table, mode, &entry) || !build_mode_findings(context, mode, entry, &found)) {
        return false;
    }
    struct json_value *mode_metadata = json_new(context->arena, JSON_OBJECT);
    json_put_literal(context->arena, mode_metadata, "exit_code", json_get_literal(entry, "exit_code"));
    json_put_literal(context->arena, context->result->metadata, mode, mode_metadata);
    return true;
}

static bool judge_modes(struct judge_context *context, const struct json_value *status)
{
    for (size_t i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        struct json_value *modes_table = NULL;
        if (!pyaccess_key(judge_access(context), status, "modes", &modes_table) || !judge_mode(context, modes_table, modes[i])) {
            return false;
        }
    }
    return true;
}

bool build_judge_status(struct judge_context *context, const struct json_value *status)
{
    struct pyaccess access = judge_access(context);
    struct json_value *value = NULL;
    if (!pyaccess_key(access, status, "query", &value)) {
        return false;
    }
    if (!json_is_string(value, "ok")) {
        judge_finding(context, "query-failed", SEVERITY_ERROR);
        return true;
    }
    if (!pyaccess_key(access, status, "targets", &value)) {
        return false;
    }
    if (!json_is_truthy(value)) {
        judge_finding(context, "no-results-targets", SEVERITY_ERROR);
        return true;
    }
    json_put_literal(context->arena, context->result->metadata, "targets", value);
    return judge_modes(context, status);
}

bool build_judge(struct judge_context *context)
{
    const char *path = NULL;
    struct json_value *status = NULL;
    return judge_path(context, "status", &path) && judge_read_json(context, path, &status) && build_judge_status(context, status);
}
