#include "baselines_judge.h"

#include "pycheck.h"

#include <string.h>

struct listed_state {
    const struct approval *cover;
    bool seen;
    long long found;
};

struct judged_finding {
    const struct json_value *finding;
    const struct json_value *measure;
    const struct baseline_entry *entry;
};

static const struct approval *cover_of(const struct baseline_judging *judging, const struct baseline_entry *entry)
{
    for (size_t i = 0; i < judging->version_count; i++) {
        const struct baseline_entry *found = baselines_find(judging->versions[i].entries, &entry->key);
        if (found != NULL && json_integer_compare(found->measure, entry->measure) >= 0) {
            const struct approval *approval = judging->versions[i].approval;
            return approval->fields[APPROVAL_STEM]->kind == JSON_NULL ? NULL : approval;
        }
    }
    return NULL;
}

static struct json_value *copy_without(struct arena *arena, const struct json_value *object, struct name_list names)
{
    struct json_value *copy = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < object->count; i++) {
        if (!pycheck_name_in(object->members[i].key, names)) {
            json_put(arena, copy, object->members[i].key, object->members[i].value);
        }
    }
    return copy;
}

static struct json_value *same_measure(struct arena *arena, const struct json_value *measure)
{
    struct json_value *copy = json_new(arena, JSON_INTEGER);
    *copy = *measure;
    return copy;
}

static void keep_grown(const struct baseline_judging *judging, const struct judged_finding *judged)
{
    static const char *const names[] = {"baseline_measure", "measure"};
    struct arena *arena = judging->context->arena;
    bool counted = judged->entry->counted;
    struct json_value *copy = copy_without(arena, judged->finding, (struct name_list){names, counted ? 2 : 1});
    json_put_literal(arena, copy, names[0], same_measure(arena, judged->entry->measure));
    if (counted) {
        json_put_literal(arena, copy, names[1], same_measure(arena, judged->measure));
    }
    json_append(arena, judging->out, copy);
}

static void tolerate(const struct baseline_judging *judging, const struct judged_finding *judged)
{
    static const char *const names[] = {"rule", "severity", "violation", "entry"};
    struct arena *arena = judging->context->arena;
    struct json_value *copy = copy_without(arena, judged->finding, (struct name_list){names, 4});
    json_put_literal(arena, copy, "rule", json_literal(arena, baselines_rule));
    json_put_literal(arena, copy, "severity", json_literal(arena, "info"));
    json_put_literal(arena, copy, "violation", json_string(arena, judged->entry->key.rule));
    json_put_literal(arena, copy, "entry", json_string(arena, baselines_key_text(arena, &judged->entry->key)));
    json_append(arena, judging->out, copy);
}

static bool judge_listed(const struct baseline_judging *judging, struct judged_finding *judged, struct listed_state *state)
{
    state->seen = true;
    state->cover = cover_of(judging, judged->entry);
    if (judged->measure == NULL || json_integer_compare(judged->measure, judged->entry->measure) > 0) {
        keep_grown(judging, judged);
        return true;
    }
    if (state->cover != NULL) {
        tolerate(judging, judged);
        return approvals_use(judging->context, judging->used, state->cover);
    }
    return false;
}

static struct listed_state *state_of(const struct baseline_judging *judging, struct listed_state *states, struct judged_finding *judged)
{
    if (judged->entry == NULL) {
        return NULL;
    }
    struct listed_state *state = &states[judged->entry - judging->listed->items];
    if (judged->entry->counted) {
        judged->measure = json_integer(judging->context->arena, state->found);
    }
    return state;
}

static bool judge_finding_at(const struct baseline_judging *judging, struct json_value *finding, struct listed_state *states)
{
    struct pyaccess access = judge_access(judging->context);
    struct baseline_entry known = {{text_of(""), text_of(""), text_of("")}, NULL, false};
    if (finding->kind != JSON_OBJECT) {
        return pyaccess_no_attribute(access, finding, "get");
    }
    if (json_is_string(json_get_literal(finding, "severity"), "error") &&
        !baselines_finding_entry(access, judging->check, finding, &known)) {
        return false;
    }
    struct judged_finding judged = {finding, known.measure, baselines_find(judging->listed, &known.key)};
    struct listed_state *state = state_of(judging, states, &judged);
    if (state != NULL && (!state->seen || judged.entry->counted) && judge_listed(judging, &judged, state)) {
        return true;
    }
    if (judging->context->failure->raised) {
        return false;
    }
    json_append(judging->context->arena, judging->out, finding);
    return true;
}

static void add_entry_finding(const struct baseline_judging *judging, const char *rule, const struct baseline_entry *entry)
{
    struct arena *arena = judging->context->arena;
    struct json_value *finding = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, finding, "rule", json_literal(arena, rule));
    json_put_literal(arena, finding, "severity", json_literal(arena, "error"));
    json_put_literal(arena, finding, "check", json_string(arena, judging->check));
    json_put_literal(arena, finding, "entry", json_string(arena, baselines_key_text(arena, &entry->key)));
    json_put_literal(arena, finding, "measure", same_measure(arena, entry->measure));
    json_append(arena, judging->out, finding);
}

static long long add_listed(const struct baseline_judging *judging, const struct listed_state *states, const char *rule, bool seen)
{
    long long count = 0;
    for (size_t i = 0; i < judging->listed->count; i++) {
        if (states[i].seen == seen && states[i].cover == NULL) {
            add_entry_finding(judging, rule, &judging->listed->items[i]);
            count++;
        }
    }
    return count;
}

static bool count_baselined(const struct baseline_judging *judging, struct json_value *counts)
{
    long long count = 0;
    for (size_t i = 0; i < judging->out->count; i++) {
        struct json_value *rule = NULL;
        if (!pyaccess_key(judge_access(judging->context), judging->out->items[i], "rule", &rule)) {
            return false;
        }
        count += json_is_string(rule, baselines_rule) ? 1 : 0;
    }
    json_put_literal(judging->context->arena, counts, "baselined", json_integer(judging->context->arena, count));
    return true;
}

static bool any_counted(const struct baseline *listed)
{
    for (size_t i = 0; i < listed->count; i++) {
        if (listed->items[i].counted) {
            return true;
        }
    }
    return false;
}

static bool count_found(const struct baseline_judging *judging, const struct json_value *findings, struct listed_state *states)
{
    struct pyaccess access = judge_access(judging->context);
    size_t total = any_counted(judging->listed) ? findings->count : 0;
    for (size_t i = 0; i < total && findings->items[i]->kind == JSON_OBJECT; i++) {
        struct baseline_entry known = {{text_of(""), text_of(""), text_of("")}, NULL, false};
        if (json_is_string(json_get_literal(findings->items[i], "severity"), "error") &&
            !baselines_finding_entry(access, judging->check, findings->items[i], &known)) {
            return false;
        }
        const struct baseline_entry *entry = known.counted ? baselines_find(judging->listed, &known.key) : NULL;
        if (entry != NULL) {
            states[entry - judging->listed->items].found++;
        }
    }
    return true;
}

bool baselines_judge(const struct baseline_judging *judging, const struct json_value *findings, struct json_value **counts)
{
    struct arena *arena = judging->context->arena;
    struct listed_state *states = arena_allocate(arena, (judging->listed->count + 1) * sizeof *states);
    memset(states, 0, judging->listed->count * sizeof *states);
    if (!count_found(judging, findings, states)) {
        return false;
    }
    for (size_t i = 0; i < findings->count; i++) {
        if (!judge_finding_at(judging, findings->items[i], states)) {
            return false;
        }
    }
    *counts = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, *counts, "listed", json_integer(arena, (long long)judging->listed->count));
    json_put_literal(arena, *counts, "stale", json_integer(arena, add_listed(judging, states, "stale-baseline", false)));
    json_put_literal(arena, *counts, "unsigned", json_integer(arena, add_listed(judging, states, "baseline-unsigned", true)));
    json_put_literal(arena, *counts, "signed_versions", json_integer(arena, (long long)judging->version_count));
    return count_baselined(judging, *counts);
}
