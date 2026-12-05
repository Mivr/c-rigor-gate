#include "kill.h"

#include "item_work.h"
#include "json_files.h"
#include "normalise.h"
#include "pycheck.h"
#include "pytext.h"

static bool is_failed_check(const struct json_value *result)
{
    const struct json_value *reason = json_get_literal(result, "reason");
    bool passed = json_is_string(json_get_literal(result, "status"), "pass");
    return !passed && reason != NULL && reason->kind == JSON_STRING && normalise_is_check_failure(reason->string);
}

static bool find_failed_check(struct work work, struct text results, bool *found)
{
    while (results.length > 0 && !*found) {
        size_t length = text_find(results, text_of("\n"), 0);
        struct json_value *result = NULL;
        if (length > 0 && !json_parse_line(work, text_slice(results, 0, length), &result)) {
            return false;
        }
        *found = result != NULL && is_failed_check(result);
        results = text_from(results, length < results.length ? length + 1 : length);
    }
    return true;
}

static bool has_failed_check(struct work work, struct text results, bool *found)
{
    struct arena scratch;
    bool searched = find_failed_check(item_work_open(work, &scratch), results, found);
    item_work_close(work, &scratch);
    return searched;
}

bool kill_is_final(struct work work, const struct json_value *record, bool *kills)
{
    struct json_value *status = NULL;
    struct json_value *timed_out = NULL;
    struct json_value *results = NULL;
    *kills = false;
    if (!pyaccess_key(json_access(work), record, "rc", &status)) {
        return false;
    }
    if (!json_number_equals(status, 1)) {
        return true;
    }
    if (!pyaccess_key(json_access(work), record, "timed_out", &timed_out) || json_is_truthy(timed_out)) {
        return !work.failure->raised;
    }
    if (!pyaccess_key(json_access(work), record, "results", &results) || !json_is_truthy(results)) {
        return !work.failure->raised;
    }
    if (results->kind != JSON_STRING) {
        return pyaccess_no_attribute(json_access(work), results, "split");
    }
    return has_failed_check(work, results->string, kills);
}

static bool find_killer(struct work work, const struct json_member *run, struct json_value **killer)
{
    bool skipped = false;
    bool kills = false;
    if (!pycheck_contains_text(json_access(work), run->value, text_of("killed_by"), &skipped)) {
        return false;
    }
    if (skipped) {
        return pyaccess_key(json_access(work), run->value, "killed_by", killer);
    }
    if (!kill_is_final(work, run->value, &kills)) {
        return false;
    }
    *killer = kills ? json_string(work.arena, run->key) : NULL;
    return true;
}

bool kill_of_prior(struct work work, const char *path, struct json_value **killer)
{
    struct json_value *prior = NULL;
    struct json_value *runs = NULL;
    if (!json_file_read(work, path, &prior) || !pyaccess_key(json_access(work), prior, "runs", &runs)) {
        return false;
    }
    if (runs->kind != JSON_OBJECT) {
        return pyaccess_no_attribute(json_access(work), runs, "items");
    }
    for (size_t i = 0; i < runs->count && *killer == NULL; i++) {
        if (!find_killer(work, &runs->members[i], killer)) {
            return false;
        }
    }
    return true;
}
