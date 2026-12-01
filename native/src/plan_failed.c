#include "plan_failed.h"

#include "text_set.h"

#include <string.h>

static bool facts_labels(struct judge_context *context, const struct json_value *items, struct text *labels)
{
    for (size_t i = 0; i < items->count; i++) {
        const struct json_value *item = items->items[i];
        if (item->kind != JSON_STRING) {
            return pyaccess_no_attribute(judge_access(context), item, "startswith");
        }
        labels[i] = item->string;
        if (labels[i].length >= 6 && memcmp(labels[i].bytes, "root//", 6) == 0) {
            labels[i].bytes += 4;
            labels[i].length -= 4;
        }
    }
    return true;
}

static bool skipped_not_run(const struct json_value *finding, const struct plan_rules *rules, const struct text_set *skipped)
{
    const struct json_value *target = json_get_literal(finding, "target");
    return json_is_string(json_get_literal(finding, "rule"), rules->not_run) && target != NULL &&
           target->kind == JSON_STRING && text_set_has(skipped, target->string);
}

static void drop_skipped(struct json_value *findings, const struct plan_rules *rules, const struct text_set *skipped)
{
    size_t kept = 0;
    for (size_t i = 0; i < findings->count; i++) {
        if (!skipped_not_run(findings->items[i], rules, skipped)) {
            findings->items[kept++] = findings->items[i];
        }
    }
    findings->count = kept;
}

bool plan_failed_findings(struct judge_context *context, const struct json_value *plan, const struct plan_rules *rules)
{
    struct json_value *failed = NULL;
    const struct json_value *items = NULL;
    if (!pyaccess_key(judge_access(context), plan, "failed", &failed) || !pyaccess_items(judge_access(context), failed, &items)) {
        return false;
    }
    struct text *labels = arena_allocate(context->arena, (items->count + 1) * sizeof *labels);
    struct text_set skipped;
    if (!facts_labels(context, items, labels)) {
        return false;
    }
    text_set_build(context->arena, labels, items->count, &skipped);
    drop_skipped(context->result->findings, rules, &skipped);
    for (size_t i = 0; i < items->count; i++) {
        struct json_value *finding = judge_finding(context, rules->build_failed, SEVERITY_ERROR);
        json_put_literal(context->arena, finding, "target", json_string(context->arena, labels[i]));
    }
    return true;
}
