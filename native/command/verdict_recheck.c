#include "verdict_recheck.h"

#include "buffer.h"
#include "check_classes.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "pyvalue.h"
#include "verdict_checks.h"

struct recheck {
    struct arena *arena;
    struct json_value *problems;
};

static void add_problem(const struct recheck *recheck, const char *before, struct text what, const char *after)
{
    struct buffer problem;
    buffer_start(&problem, recheck->arena);
    buffer_add_string(&problem, before);
    buffer_add_text(&problem, what);
    buffer_add_string(&problem, after);
    json_append(recheck->arena, recheck->problems, json_string(recheck->arena, buffer_text(&problem)));
}

static bool is_status(const struct json_value *status)
{
    static const char *const statuses[] = {"PASS", "FAIL", "BASELINED", "NOT_RUN"};
    return status != NULL && status->kind == JSON_STRING && pycheck_name_in(status->string, (struct name_list){statuses, 4});
}

static bool is_gate(const struct json_value *gate)
{
    const struct json_value *gate_id = json_get_literal(gate, "id");
    return gate_id != NULL && gate_id->kind == JSON_STRING && is_status(json_get_literal(gate, "status"));
}

static bool are_labels(const struct json_value *classes, const char *label)
{
    if (classes == NULL || classes->kind != JSON_OBJECT || label == NULL) {
        return false;
    }
    for (size_t i = 0; i < classes->count; i++) {
        const struct json_value *value = classes->members[i].value;
        if (!check_classes_is_class_id(classes->members[i].key) || value->kind != JSON_STRING || !text_is(value->string, label)) {
            return false;
        }
    }
    return true;
}

static bool has_record_keys(const struct json_value *record)
{
    static const char *const keys[] = {"key", "status", "applies", "fact", "kind", "classes", "scoped"};
    if (record->kind != JSON_OBJECT) {
        return false;
    }
    size_t count = json_get_literal(record, "scoped") == NULL ? 6 : 7;
    return pycheck_exact_keys(record, (struct name_list){keys, count});
}

static bool are_scoped(const struct json_value *record, const char *label)
{
    const struct json_value *scoped = json_get_literal(record, "scoped");
    struct text where = text_of("");
    return scoped == NULL || check_classes_scoped_problem(scoped, json_get_literal(record, "classes"), label, &where) == NULL;
}

static bool is_record(const struct json_value *record)
{
    static const char *const applies[] = {"yes", "no", "unknown"};
    if (!has_record_keys(record)) {
        return false;
    }
    const struct json_value *answer = json_get_literal(record, "applies");
    const struct json_value *kind = json_get_literal(record, "kind");
    const char *label = kind->kind == JSON_STRING ? check_classes_label(kind->string) : NULL;
    bool unknown = json_is_string(answer, "unknown");
    return answer->kind == JSON_STRING && pycheck_name_in(answer->string, (struct name_list){applies, 3}) &&
           json_get_literal(record, "fact")->kind == JSON_STRING && unknown == json_is_string(json_get_literal(record, "status"), "NOT_RUN") &&
           are_labels(json_get_literal(record, "classes"), label) && are_scoped(record, label);
}

static bool check_record(const struct recheck *recheck, const struct json_value *gate, const struct json_value *record)
{
    struct text gate_id = json_get_literal(gate, "id")->string;
    if (!is_record(record)) {
        add_problem(recheck, "the check of gate ", gate_id, " is malformed or claims a label its kind does not allow");
        return false;
    }
    bool same = pyvalue_equal(json_get_literal(record, "key"), json_get_literal(gate, "id")) &&
                pyvalue_equal(json_get_literal(record, "status"), json_get_literal(gate, "status"));
    if (!same) {
        add_problem(recheck, "the check of gate ", gate_id, " does not have its key and status");
    }
    return same;
}

static bool check_records(const struct recheck *recheck, const struct json_value *gates, const struct json_value *checks)
{
    bool good = true;
    for (size_t i = 0; i < gates->count; i++) {
        if (!is_gate(gates->items[i])) {
            add_problem(recheck, "core.gates has a malformed entry", text_of(""), "");
            return false;
        }
        good = check_record(recheck, gates->items[i], checks->items[i]) && good;
    }
    return good;
}

static bool passes(const struct json_value *checks)
{
    for (size_t i = 0; i < checks->count; i++) {
        const struct json_value *status = json_get_literal(checks->items[i], "status");
        if (!json_is_string(status, "PASS") && !json_is_string(status, "BASELINED")) {
            return false;
        }
    }
    return checks->count > 0;
}

static void check_derived(const struct recheck *recheck, const struct json_value *core, const struct json_value *checks)
{
    const struct json_value *overall = json_get_literal(core, "overall");
    const struct json_value *classes = json_get_literal(core, "classes");
    if (!json_is_string(overall, passes(checks) ? "PASS" : "FAIL")) {
        add_problem(recheck, "overall does not follow from the checks", text_of(""), "");
    }
    if (classes == NULL || !pyvalue_equal(classes, verdict_checks_classes(recheck->arena, checks))) {
        add_problem(recheck, "core.classes does not follow from the checks", text_of(""), "");
    }
}

void verdict_recheck(struct arena *arena, const struct json_value *core, struct json_value *problems)
{
    const struct recheck recheck = {arena, problems};
    const struct json_value *gates = json_get_literal(core, "gates");
    const struct json_value *checks = json_get_literal(core, "checks");
    if (gates == NULL || gates->kind != JSON_ARRAY || checks == NULL || checks->kind != JSON_ARRAY || checks->count != gates->count) {
        add_problem(&recheck, "core.checks does not list the gates", text_of(""), "");
        return;
    }
    if (check_records(&recheck, gates, checks)) {
        check_derived(&recheck, core, checks);
    }
}
