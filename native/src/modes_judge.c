#include "modes_judge.h"

#include "buffer.h"
#include "modes_dir.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "pyvalue.h"
#include "utf8.h"

#include <string.h>

enum mode {
    MODE_SAN,
    MODE_MSAN,
    MODE_TSAN,
    MODE_COUNT
};

static const char *const modes[MODE_COUNT] = {"san", "msan", "tsan"};

struct modes_plan {
    struct json_value *document;
    struct json_value *release;
    struct json_value *existing;
    struct json_value *built;
    const struct json_value *labels;
    struct json_value *twins[MODE_COUNT];
};

static bool plan_keys(struct judge_context *context, struct modes_plan *plan)
{
    struct pyaccess access = judge_access(context);
    const char *path = NULL;
    return judge_path(context, "plan", &path) && judge_read_json(context, path, &plan->document) &&
           (plan->document->kind == JSON_OBJECT || judge_internal_error(context, text_of("plan.json: must be an object"))) &&
           pyaccess_key(access, plan->document, "release", &plan->release) &&
           pyaccess_key(access, plan->document, "existing", &plan->existing) &&
           pyaccess_key(access, plan->document, "built", &plan->built);
}

static bool label_list(const struct json_value *value)
{
    if (value == NULL || value->kind != JSON_ARRAY) {
        return false;
    }
    for (size_t i = 0; i < value->count; i++) {
        if (value->items[i]->kind != JSON_STRING) {
            return false;
        }
    }
    return true;
}

static bool mode_lists(const struct json_value *table, bool required)
{
    static const char *const sides[] = {"release", "san", "msan", "tsan"};
    if (table->kind != JSON_OBJECT) {
        return false;
    }
    for (size_t i = required ? 1 : 0; i < sizeof sides / sizeof sides[0]; i++) {
        const struct json_value *listed = json_get_literal(table, sides[i]);
        if (listed == NULL ? required : !label_list(listed)) {
            return false;
        }
    }
    return true;
}

static bool plan_shape(struct judge_context *context, const struct modes_plan *plan)
{
    const char *why = NULL;
    if (!label_list(plan->release)) {
        why = "release must be a list of target labels";
    } else if (!label_list(json_get_literal(plan->document, "msan_blocked"))) {
        why = "msan_blocked must be a list of target labels";
    } else if (!mode_lists(plan->existing, true)) {
        why = "existing must map san, msan and tsan to lists of target labels";
    } else if (!mode_lists(plan->built, false)) {
        why = "built must map each mode it lists to a list of target labels";
    }
    if (why == NULL) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "plan.json: ");
    buffer_add_string(&message, why);
    return judge_internal_error(context, buffer_text(&message));
}

static struct json_value *without_suffix(struct arena *arena, struct text label, size_t cut)
{
    size_t points = utf8_count_code_points(label, label.length);
    size_t keep = points > cut ? points - cut : 0;
    size_t offset = 0;
    for (size_t i = 0; i < keep; i++) {
        size_t length = 1;
        utf8_decode(label, offset, &length);
        offset += length;
    }
    struct text kept = {label.bytes, offset};
    return json_string(arena, kept);
}

static struct json_value *sliced(struct arena *arena, const struct json_value *label, size_t cut)
{
    return without_suffix(arena, label->string, cut);
}

static void missing_release_twin(struct judge_context *context, struct json_value *label, size_t mode)
{
    struct json_value *finding = judge_finding(context, "missing-release-twin", SEVERITY_ERROR);
    json_put_literal(context->arena, finding, "target", label);
    if (mode != MODE_SAN) {
        json_put_literal(context->arena, finding, "mode", json_literal(context->arena, modes[mode]));
    }
}

static bool orphan_twins(struct judge_context *context, const struct modes_plan *plan, size_t mode)
{
    struct pyaccess access = judge_access(context);
    struct json_value *listed = NULL;
    const struct json_value *items = NULL;
    if (!pyaccess_key(access, plan->existing, modes[mode], &listed) || !pyaccess_items(access, listed, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        struct json_value *release_label = sliced(context->arena, items->items[i], strlen(modes[mode]) + 1);
        bool found = false;
        if (!pyvalue_contains(access, plan->release, release_label, &found)) {
            return false;
        }
        if (!found) {
            missing_release_twin(context, items->items[i], mode);
        }
    }
    return true;
}

struct twin_sets {
    struct text_set existing;
    const struct json_value *blocked;
    struct text_set blocked_names;
    size_t mode;
};

static struct text_set string_items(struct arena *arena, const struct json_value *items)
{
    struct text *names = arena_allocate(arena, (items->count + 1) * sizeof *names);
    struct text_set set;
    size_t count = 0;
    for (size_t i = 0; i < items->count; i++) {
        if (items->items[i]->kind == JSON_STRING) {
            names[count++] = items->items[i]->string;
        }
    }
    text_set_build(arena, names, count, &set);
    return set;
}

static bool twin_sets(struct judge_context *context, const struct modes_plan *plan, size_t mode, struct twin_sets *sets)
{
    struct pyaccess access = judge_access(context);
    struct json_value *existing = NULL;
    struct json_value *blocked = NULL;
    const struct json_value *existing_items = NULL;
    sets->mode = mode;
    if (!pyaccess_key(access, plan->existing, modes[mode], &existing) || !pyvalue_hashable_items(access, existing, &existing_items) ||
        !pyaccess_key(access, plan->document, "msan_blocked", &blocked) || !pyvalue_hashable_items(access, blocked, &sets->blocked)) {
        return false;
    }
    sets->existing = string_items(context->arena, existing_items);
    sets->blocked_names = string_items(context->arena, sets->blocked);
    return true;
}

static bool skipped(const struct twin_sets *sets, const struct json_value *label)
{
    return sets->mode == MODE_MSAN && text_set_has(&sets->blocked_names, label->string);
}

static struct json_value *twin_of(struct arena *arena, const struct json_value *label, size_t mode)
{
    struct buffer twin;
    buffer_start(&twin, arena);
    pystr_value(&twin, label);
    buffer_add_byte(&twin, '_');
    buffer_add_string(&twin, modes[mode]);
    return json_string(arena, buffer_text(&twin));
}

static void missing_twin(struct judge_context *context, size_t mode, struct json_value *label)
{
    struct buffer rule;
    buffer_start(&rule, context->arena);
    buffer_add_string(&rule, "missing-");
    buffer_add_string(&rule, modes[mode]);
    buffer_add_string(&rule, "-twin");
    json_put_literal(context->arena, judge_finding(context, rule.bytes, SEVERITY_ERROR), "target", label);
}

static bool twin_of_label(struct judge_context *context, struct modes_plan *plan, const struct twin_sets *sets,
                          struct json_value *label)
{
    if (skipped(sets, label)) {
        return true;
    }
    struct json_value *twin = twin_of(context->arena, label, sets->mode);
    if (text_set_has(&sets->existing, twin->string)) {
        json_append(context->arena, plan->twins[sets->mode], twin);
    } else {
        missing_twin(context, sets->mode, label);
    }
    return true;
}

static bool twins_of(struct judge_context *context, struct modes_plan *plan, size_t mode)
{
    struct twin_sets sets;
    if (!twin_sets(context, plan, mode, &sets) || !pyaccess_items(judge_access(context), plan->release, &plan->labels)) {
        return false;
    }
    plan->twins[mode] = json_new(context->arena, JSON_ARRAY);
    for (size_t i = 0; i < plan->labels->count; i++) {
        if (!twin_of_label(context, plan, &sets, plan->labels->items[i])) {
            return false;
        }
    }
    return true;
}

static void build_failed(struct judge_context *context, struct json_value *label, const char *mode)
{
    struct json_value *finding = judge_finding(context, "modes-build-failed", SEVERITY_ERROR);
    json_put_literal(context->arena, finding, "target", label);
    json_put_literal(context->arena, finding, "mode", json_literal(context->arena, mode));
}

static bool unbuilt(struct judge_context *context, const struct json_value *labels, const struct json_value *built, const char *mode)
{
    for (size_t i = 0; i < labels->count; i++) {
        bool found = false;
        if (!pyvalue_contains(judge_access(context), built, labels->items[i], &found)) {
            return false;
        }
        if (!found) {
            build_failed(context, labels->items[i], mode);
        }
    }
    return true;
}

static bool built_checks(struct judge_context *context, const struct modes_plan *plan)
{
    struct json_value *release_built = NULL;
    struct json_value *empty = json_new(context->arena, JSON_ARRAY);
    if (!pyaccess_key(judge_access(context), plan->built, "release", &release_built) ||
        !unbuilt(context, plan->labels, release_built, "release")) {
        return false;
    }
    for (size_t mode = 0; mode < MODE_COUNT; mode++) {
        struct json_value *built = json_get_literal(plan->built, modes[mode]);
        if (!unbuilt(context, plan->twins[mode], built == NULL ? empty : built, modes[mode])) {
            return false;
        }
    }
    return true;
}

static bool one_side(struct judge_context *context, struct text before, const struct text_set *left, const struct text_set *right)
{
    struct text_set first = text_set_minus(context->arena, left, right);
    struct text_set second = text_set_minus(context->arena, right, left);
    struct text_set both = text_set_join(context->arena, &first, &second);
    if (both.count == 0) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_text(&message, before);
    pycheck_texts(&message, both.items, both.count);
    return judge_internal_error(context, buffer_text(&message));
}

static struct text_set target_names(struct arena *arena, const struct mode_dir *dir)
{
    struct text *names = arena_allocate(arena, (dir->count + 1) * sizeof *names);
    struct text_set set;
    for (size_t i = 0; i < dir->count; i++) {
        names[i] = dir->targets[i].label;
    }
    text_set_build(arena, names, dir->count, &set);
    return set;
}

static struct text_set unit_names(struct arena *arena, const struct mode_target *target)
{
    struct text *names = arena_allocate(arena, (target->count + 1) * sizeof *names);
    struct text_set set;
    for (size_t i = 0; i < target->count; i++) {
        names[i] = target->units[i].name;
    }
    text_set_build(arena, names, target->count, &set);
    return set;
}

struct divergence {
    const struct mode_target *target;
    struct text unit;
    const char *only_in;
};

static void divergent(struct judge_context *context, const struct divergence *where, const struct mode_item *item)
{
    const struct mode_target *target = where->target;
    struct text unit = where->unit;
    const char *only_in = where->only_in;
    struct arena *arena = context->arena;
    struct json_value *finding = judge_finding(context, "mode-divergent-code", SEVERITY_ERROR);
    json_put_literal(arena, finding, "target", json_string(arena, target->label));
    json_put_literal(arena, finding, "unit", json_string(arena, unit));
    json_put_literal(arena, finding, "only_in", json_literal(arena, only_in));
    json_put_literal(arena, finding, "item_kind", json_literal(arena, item->kind));
    json_put_literal(arena, finding, "item", json_string(arena, item->item));
    json_put_literal(arena, finding, "file", json_string(arena, item->file));
    json_put_literal(arena, finding, "line", item->line);
}

static void only_in(struct judge_context *context, const struct divergence *where, const struct mode_items *mine,
                    const struct mode_items *theirs)
{
    size_t j = 0;
    for (size_t i = 0; i < mine->count; i++) {
        while (j < theirs->count && mode_item_compare(&theirs->items[j], &mine->items[i]) < 0) {
            j++;
        }
        if (j == theirs->count || mode_item_compare(&theirs->items[j], &mine->items[i]) != 0) {
            divergent(context, where, &mine->items[i]);
        }
    }
}

static void compare_unit(struct judge_context *context, const struct divergence *other_side, const struct mode_unit *release,
                         const struct mode_unit *other)
{
    struct divergence release_side = {other_side->target, other_side->unit, "release"};
    only_in(context, &release_side, &release->items, &other->items);
    only_in(context, other_side, &other->items, &release->items);
}

static bool compare_target(struct judge_context *context, const struct mode_target *release, const struct mode_target *other,
                           const char *mode)
{
    struct text_set left = unit_names(context->arena, release);
    struct text_set right = unit_names(context->arena, other);
    struct buffer before;
    buffer_start(&before, context->arena);
    buffer_add_text(&before, release->label);
    buffer_add_string(&before, ": units in one mode only: ");
    if (!one_side(context, buffer_text(&before), &left, &right)) {
        return false;
    }
    for (size_t i = 0; i < release->count; i++) {
        struct divergence other_side = {release, release->units[i].name, mode};
        compare_unit(context, &other_side, &release->units[i], &other->units[i]);
    }
    return true;
}

bool modes_compare(struct judge_context *context, const struct modes_sides *sides, struct modes_counts *counts)
{
    struct mode_dir release;
    struct mode_dir other;
    if (!modes_load_dir(context->arena, sides->release, &release, context->failure) ||
        !modes_load_dir(context->arena, sides->other, &other, context->failure)) {
        return false;
    }
    struct text_set left = target_names(context->arena, &release);
    struct text_set right = target_names(context->arena, &other);
    if (!one_side(context, text_of("targets in one mode only: "), &left, &right)) {
        return false;
    }
    for (size_t i = 0; i < release.count; i++) {
        if (!compare_target(context, &release.targets[i], &other.targets[i], sides->other_mode)) {
            return false;
        }
    }
    *counts = (struct modes_counts){release.count, release.units};
    return true;
}

static bool release_side(struct judge_context *context, size_t mode, const char **path)
{
    struct buffer role;
    buffer_start(&role, context->arena);
    buffer_add_string(&role, "release_");
    buffer_add_string(&role, modes[mode]);
    const struct json_value *value = json_get_literal(context->manifest->inputs, role.bytes);
    if (value != NULL && value->kind == JSON_STRING && value->string.length > 0) {
        return judge_path(context, role.bytes, path);
    }
    return judge_path(context, "release", path);
}

static bool compare_modes(struct judge_context *context, const struct modes_plan *plan)
{
    struct arena *arena = context->arena;
    size_t san_units = 0;
    for (size_t mode = 0; mode < MODE_COUNT; mode++) {
        struct modes_sides sides = {NULL, NULL, modes[mode]};
        struct modes_counts counts = {0, 0};
        if (plan->twins[mode]->count == 0) {
            continue;
        }
        if (!release_side(context, mode, &sides.release) || !judge_path(context, modes[mode], &sides.other) || !modes_compare(context, &sides, &counts)) {
            return false;
        }
        struct buffer key;
        buffer_start(&key, arena);
        buffer_add_string(&key, modes[mode]);
        buffer_add_string(&key, "_units");
        json_put(arena, context->result->metadata, buffer_text(&key), json_integer(arena, (long long)counts.units));
        san_units = mode == MODE_SAN ? counts.units : san_units;
    }
    json_put_literal(arena, context->result->metadata, "units", json_integer(arena, (long long)san_units));
    return true;
}

static bool twins_and_builds(struct judge_context *context, struct modes_plan *plan)
{
    for (size_t mode = 0; mode < MODE_COUNT; mode++) {
        if (!twins_of(context, plan, mode)) {
            return false;
        }
    }
    if (!built_checks(context, plan)) {
        return false;
    }
    json_put_literal(context->arena, context->result->metadata, "targets",
                     json_integer(context->arena, (long long)plan->release->count));
    return true;
}

bool modes_judge(struct judge_context *context)
{
    struct modes_plan plan;
    memset(&plan, 0, sizeof plan);
    if (!plan_keys(context, &plan) || !plan_shape(context, &plan)) {
        return false;
    }
    for (size_t mode = 0; mode < MODE_COUNT; mode++) {
        if (!orphan_twins(context, &plan, mode)) {
            return false;
        }
    }
    if (!json_is_truthy(plan.release)) {
        judge_finding(context, "no-mode-targets", SEVERITY_ERROR);
        return true;
    }
    if (!twins_and_builds(context, &plan)) {
        return false;
    }
    return context->result->findings->count > 0 || compare_modes(context, &plan);
}
