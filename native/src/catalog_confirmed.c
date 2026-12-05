#include "catalog_run.h"

enum { SIDE_SCHEMA = 1 };

static const char *const mode_names[] = {"release", "san", "msan", "tsan", "android"};
static const char *const check_names[] = {"size", "alignment", "offset", "type", "rows"};

struct confirming {
    struct catalog_run *run;
    const struct catalog_sides *sides;
    bool trusted;
};

static bool is_one_of(struct text word, const char *const *names, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (text_is(word, names[i])) {
            return true;
        }
    }
    return false;
}

static struct json_value *not_confirmed(struct confirming *confirming, const char *check, struct text mode)
{
    struct arena *arena = confirming->run->context->arena;
    struct json_value *finding = catalog_judge_finding(confirming->run, "layout-not-confirmed", SEVERITY_ERROR, confirming->sides->item->scope);
    json_put_literal(arena, finding, "check", json_literal(arena, check));
    json_put_literal(arena, finding, "mode", json_string(arena, mode));
    confirming->trusted = false;
    return finding;
}

static bool read_modes(struct confirming *confirming, const char *name, struct json_value **modes)
{
    struct catalog_run *run = confirming->run;
    struct json_value *document = NULL;
    if (!catalog_read_side(run, confirming->sides->item, name, &document)) {
        return false;
    }
    *modes = json_get_literal(document, "modes");
    bool shaped = document->kind == JSON_OBJECT && json_number_equals(json_get_literal(document, "schema"), SIDE_SCHEMA) && *modes != NULL &&
                  (*modes)->kind == JSON_OBJECT && json_get_literal(*modes, "release") != NULL;
    for (size_t i = 0; shaped && i < (*modes)->count; i++) {
        shaped = is_one_of((*modes)->members[i].key, mode_names, sizeof mode_names / sizeof mode_names[0]);
    }
    return shaped || catalog_refuse(run->context, "not a list of the build modes: ", text_of(name));
}

static bool same_scans(struct confirming *confirming)
{
    struct json_value *modes = NULL;
    if (!read_modes(confirming, "modes.json", &modes)) {
        return false;
    }
    for (size_t i = 0; i < modes->count; i++) {
        const struct json_value *same = modes->members[i].value;
        if (same->kind != JSON_TRUE && same->kind != JSON_FALSE) {
            return catalog_refuse(confirming->run->context, "a mode of modes.json is not true or false: ", modes->members[i].key);
        }
        if (same->kind == JSON_FALSE) {
            not_confirmed(confirming, "scan-mode", modes->members[i].key);
        }
    }
    return true;
}

static bool is_plain(struct text value)
{
    for (size_t i = 0; i < value.length; i++) {
        if (value.bytes[i] < ' ' || value.bytes[i] > '~') {
            return false;
        }
    }
    return true;
}

static void failed_check(struct confirming *confirming, struct text mode, const struct json_value *message)
{
    struct arena *arena = confirming->run->context->arena;
    struct text said = message->kind == JSON_STRING ? message->string : text_of("");
    struct text prefix = text_of("catalog: ");
    size_t space = prefix.length;
    while (space < said.length && said.bytes[space] != ' ') {
        space++;
    }
    struct text check = {said.bytes + prefix.length, space - prefix.length};
    bool known = text_starts_with(said, prefix) && is_plain(said) && space < said.length &&
                 is_one_of(check, check_names, sizeof check_names / sizeof check_names[0]);
    struct json_value *finding = not_confirmed(confirming, known ? arena_copy(arena, check.bytes, check.length) : "compile", mode);
    struct text subject = known ? (struct text){said.bytes + space + 1, said.length - space - 1} : text_of("");
    json_put_literal(arena, finding, "subject", known ? json_string(arena, subject) : json_new(arena, JSON_NULL));
}

static bool is_compile_result(const struct json_value *done, const struct json_value *message)
{
    bool flag = done != NULL && (done->kind == JSON_TRUE || done->kind == JSON_FALSE);
    return flag && message != NULL && (message->kind == JSON_STRING || message->kind == JSON_NULL);
}

static bool compiled(struct confirming *confirming)
{
    struct json_value *modes = NULL;
    if (!read_modes(confirming, "confirm.json", &modes)) {
        return false;
    }
    for (size_t i = 0; i < modes->count; i++) {
        const struct json_value *mode = modes->members[i].value;
        const struct json_value *done = mode->kind == JSON_OBJECT ? json_get_literal(mode, "compiled") : NULL;
        const struct json_value *message = mode->kind == JSON_OBJECT ? json_get_literal(mode, "message") : NULL;
        if (!is_compile_result(done, message)) {
            return catalog_refuse(confirming->run->context, "a mode of confirm.json is not {compiled, message}: ", modes->members[i].key);
        }
        if (done->kind == JSON_FALSE) {
            failed_check(confirming, modes->members[i].key, message);
        }
    }
    return true;
}

bool catalog_confirmed(struct catalog_run *run, const struct catalog_sides *sides, bool *trusted)
{
    struct confirming confirming = {run, sides, true};
    bool read = same_scans(&confirming) && (!sides->scan_clean || compiled(&confirming));
    *trusted = confirming.trusted;
    return read;
}
