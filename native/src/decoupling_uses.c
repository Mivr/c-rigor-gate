#include "decoupling_run.h"

#include "pycheck.h"

static const char *const judged_kinds[] = {"c_library", "c_binary", "c_test", "c_fuzz", "c_android_so"};
static const char *const writable_sections[] = {"data", "bss", "tls"};

bool decoupling_is_judged(const struct decoupling_target *target)
{
    return pycheck_name_in(target->kind, (struct name_list){judged_kinds, sizeof judged_kinds / sizeof judged_kinds[0]});
}

static bool lacks_facts(const struct decoupling_run *run, const struct decoupling_target *target)
{
    return facts_find(&run->facts, target->label) == NULL && decoupling_is_judged(target) && target->srcs.count > 0;
}

bool decoupling_require_facts(struct decoupling_run *run)
{
    const struct decoupling_target *first = NULL;
    struct arena *arena = run->context->arena;
    for (size_t i = 0; i < run->head.count; i++) {
        const struct decoupling_target *target = &run->head.targets[i];
        if ((first == NULL || target->position < first->position) && lacks_facts(run, target)) {
            first = target;
        }
    }
    if (first != NULL) {
        return judge_internal_error(run->context, buffer_wrapped(arena, "decoupling: no facts for ", first->label, ""));
    }
    run->exports = arena_allocate(arena, (run->facts.count + 1) * sizeof *run->exports);
    for (size_t i = 0; i < run->facts.count; i++) {
        run->exports[i] = facts_exports(arena, &run->facts.items[i]);
    }
    return true;
}

static const struct text_set *exports_of(const struct decoupling_run *run, struct text label)
{
    const struct facts *facts = facts_find(&run->facts, label);
    return facts == NULL ? NULL : &run->exports[facts - run->facts.items];
}

struct text_set decoupling_wanted(const struct decoupling_run *run, const struct decoupling_target *target)
{
    struct arena *arena = run->context->arena;
    const struct facts *facts = facts_find(&run->facts, target->label);
    struct text_set wanted = {NULL, 0};
    struct buffer names;
    buffer_start(&names, arena);
    for (size_t i = 0; facts != NULL && i < facts->unit_count; i++) {
        const struct text_set *undefined = &facts->units[i].undefined;
        buffer_add(&names, (const char *)undefined->items, undefined->count * sizeof *undefined->items);
    }
    if (names.length > 0) {
        text_set_build(arena, (const struct text *)(const void *)names.bytes, names.length / sizeof(struct text), &wanted);
        wanted = text_set_minus(arena, &wanted, exports_of(run, target->label));
    }
    return wanted;
}

bool decoupling_uses(const struct decoupling_run *run, const struct text_set *wanted, struct text dep)
{
    const struct text_set *exports = exports_of(run, dep);
    if (exports == NULL) {
        return false;
    }
    const struct text_set *fewer = wanted->count < exports->count ? wanted : exports;
    const struct text_set *more = fewer == wanted ? exports : wanted;
    for (size_t i = 0; i < fewer->count; i++) {
        if (text_set_has(more, fewer->items[i])) {
            return true;
        }
    }
    return false;
}

bool decoupling_outside(const struct decoupling_run *run, const struct decoupling_target *target, struct text_set *outside)
{
    struct arena *arena = run->context->arena;
    struct text_set inside;
    struct buffer names;
    if (facts_find(&run->facts, target->label) == NULL) {
        return false;
    }
    *outside = decoupling_wanted(run, target);
    buffer_start(&names, arena);
    for (size_t i = 0; i < decoupling_link_count(target); i++) {
        const struct text_set *exports = exports_of(run, decoupling_dep(target, i));
        if (exports != NULL) {
            buffer_add(&names, (const char *)exports->items, exports->count * sizeof *exports->items);
        }
    }
    text_set_build(arena, (const struct text *)(const void *)names.bytes, names.length / sizeof(struct text), &inside);
    *outside = text_set_minus(arena, outside, &inside);
    return true;
}

bool decoupling_has_state(const struct decoupling_run *run, const struct decoupling_target *target)
{
    const struct facts *facts = facts_find(&run->facts, target->label);
    for (size_t i = 0; facts != NULL && i < facts->unit_count; i++) {
        const struct facts_unit *unit = &facts->units[i];
        for (size_t j = 0; j < unit->data_count; j++) {
            if (pycheck_name_in(unit->data[j].section, (struct name_list){writable_sections, 3})) {
                return true;
            }
        }
    }
    return false;
}
