#include "catalog_run.h"

static bool same_use(const struct structure_fact *left, const struct structure_fact *right)
{
    bool place = text_equal(left->file, right->file) && left->line->integer == right->line->integer;
    return place && text_equal(left->kind, right->kind) && text_equal(left->target, right->target);
}

static bool unit_has(const struct structure_unit *unit, const struct structure_fact *use)
{
    for (size_t i = 0; i < unit->catalog_casts.count; i++) {
        if (same_use(&unit->catalog_casts.items[i], use)) {
            return true;
        }
    }
    return false;
}

static bool seen_before(const struct structure_set *structures, size_t module, size_t unit, const struct structure_fact *use)
{
    for (size_t i = 0; i <= module; i++) {
        const struct structure *earlier = &structures->items[i];
        size_t units = structure_is_test_only(earlier) ? 0 : i == module ? unit : earlier->unit_count;
        for (size_t j = 0; j < units; j++) {
            if (unit_has(&earlier->units[j], use)) {
                return true;
            }
        }
    }
    return false;
}

static void report(struct catalog_run *run, const struct structure_fact *use)
{
    struct arena *arena = run->context->arena;
    struct json_value *finding = judge_finding(run->context, "catalog-cast", SEVERITY_ERROR);
    json_put_literal(arena, finding, "path", json_string(arena, use->file));
    json_put_literal(arena, finding, "line", json_integer(arena, use->line->integer));
    json_put_literal(arena, finding, "kind", json_string(arena, use->kind));
    json_put_literal(arena, finding, "type", json_string(arena, use->target));
}

static void report_unit(struct catalog_run *run, size_t module, size_t unit)
{
    const struct structure_facts *uses = &run->structures.items[module].units[unit].catalog_casts;
    for (size_t i = 0; i < uses->count; i++) {
        if (!seen_before(&run->structures, module, unit, &uses->items[i])) {
            report(run, &uses->items[i]);
        }
    }
}

bool catalog_casts(struct catalog_run *run)
{
    for (size_t i = 0; i < run->structures.count; i++) {
        const struct structure *module = &run->structures.items[i];
        for (size_t j = 0; !structure_is_test_only(module) && j < module->unit_count; j++) {
            report_unit(run, i, j);
        }
    }
    return true;
}
