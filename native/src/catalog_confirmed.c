#include "catalog_run.h"

#include "directory.h"
#include "file_io.h"

enum { SIDE_SCHEMA = 1, CONFIRM_KEYS = 3 };

static const char *const mode_names[] = {"release", "san", "msan", "tsan", "android"};
static const char *const check_names[] = {"size", "alignment", "offset", "type", "value", "object", "member", "byte-order"};

struct confirming {
    struct catalog_run *run;
    const struct catalog_sides *sides;
    bool trusted;
    struct directory_listing modes;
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

static const char *mode_path(struct confirming *confirming, struct text mode, const char *name)
{
    struct arena *arena = confirming->run->context->arena;
    const char *scope = directory_join(arena, confirming->run->scans, confirming->sides->item->name);
    const char *place = directory_join(arena, scope, mode);
    return name == NULL ? place : directory_join(arena, place, text_of(name));
}

static bool list_modes(struct confirming *confirming)
{
    struct judge_context *context = confirming->run->context;
    const char *scope = directory_join(context->arena, confirming->run->scans, confirming->sides->item->name);
    if (!directory_list(context->arena, scope, &confirming->modes, context->failure)) {
        return false;
    }
    for (size_t i = 0; i < confirming->modes.count; i++) {
        struct text mode = confirming->modes.names[i];
        const char *place = mode_path(confirming, mode, NULL);
        if (!is_one_of(mode, mode_names, sizeof mode_names / sizeof mode_names[0]) || path_is_link(place) || !directory_exists(place)) {
            return catalog_refuse(context, "not a build mode of the scans: ", mode);
        }
    }
    return true;
}

static struct json_value *not_confirmed(struct confirming *confirming, const char *check, struct text mode)
{
    struct arena *arena = confirming->run->context->arena;
    struct json_value *finding = catalog_judge_finding(confirming->run, "layout-not-confirmed", SEVERITY_ERROR, confirming->sides->item->name);
    json_put_literal(arena, finding, "check", json_literal(arena, check));
    json_put_literal(arena, finding, "mode", json_string(arena, mode));
    confirming->trusted = false;
    return finding;
}

static bool same_scans(struct confirming *confirming)
{
    struct judge_context *context = confirming->run->context;
    struct text release;
    if (!file_read(context->arena, mode_path(confirming, text_of("release"), "scan.json"), &release, context->failure)) {
        return false;
    }
    for (size_t i = 0; i < confirming->modes.count; i++) {
        struct text mode = confirming->modes.names[i];
        struct text other;
        if (!file_read(context->arena, mode_path(confirming, mode, "scan.json"), &other, context->failure)) {
            return false;
        }
        if (!text_equal(other, release)) {
            not_confirmed(confirming, "scan-mode", mode);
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

static bool is_compile_result(const struct json_value *result)
{
    const struct json_value *done = json_get_literal(result, "compiled");
    const struct json_value *message = json_get_literal(result, "message");
    bool shaped = result->kind == JSON_OBJECT && result->count == CONFIRM_KEYS && json_number_equals(json_get_literal(result, "schema"), SIDE_SCHEMA);
    bool flag = done != NULL && (done->kind == JSON_TRUE || done->kind == JSON_FALSE);
    return shaped && flag && message != NULL && (message->kind == JSON_STRING || message->kind == JSON_NULL);
}

static bool compiled(struct confirming *confirming)
{
    struct judge_context *context = confirming->run->context;
    for (size_t i = 0; i < confirming->modes.count; i++) {
        struct text mode = confirming->modes.names[i];
        struct json_value *result = NULL;
        if (!judge_read_json(context, mode_path(confirming, mode, "confirm.json"), &result)) {
            return false;
        }
        if (!is_compile_result(result)) {
            return catalog_refuse(context, "not {schema, compiled, message}: the confirm.json of mode ", mode);
        }
        if (json_get_literal(result, "compiled")->kind == JSON_FALSE) {
            failed_check(confirming, mode, json_get_literal(result, "message"));
        }
    }
    return true;
}

bool catalog_confirmed(struct catalog_run *run, const struct catalog_sides *sides, bool *trusted)
{
    struct confirming confirming = {run, sides, true, {NULL, 0}};
    bool read = list_modes(&confirming) && same_scans(&confirming) && (!sides->scan_clean || compiled(&confirming));
    *trusted = confirming.trusted;
    return read;
}
