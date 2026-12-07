#include "wiring.h"

#include <stdint.h>

struct wiring_spec {
    const char *type;
    const char *const *members;
    enum wiring_kind row;
};

static const char *const application_members[] = {"name", "systems", "system_count", "routes", "route_count", NULL};
static const char *const system_members[] = {"name",   "subsystems",  "subsystem_count", "foreign",    "shared",      "shared_count", "inputs",
                                             "input_count", "outlets", "outlet_count",    "step_bytes", "inbox_bytes", "inbox_inputs", NULL};
static const char *const systems_members[] = {NULL};
static const char *const subsystem_members[] = {"name", "catalog", "instances", "instance_count", NULL};
static const char *const instance_members[] = {"module", "state", "initial", "state_bytes", "binds", "bind_count", NULL};
static const char *const bind_members[] = {"slot", "kind", NULL};
static const char *const kind_ref_members[] = {"kind", "entry", NULL};
static const char *const route_members[] = {"from", "from_kind", "into", "into_kind", "entry", "backfill", NULL};
static const char *const module_members[] = {"name",          "handlers", "handler_count", "reads",      "read_count",    "selectors",
                                             "selector_count", "slots",    "slot_count",    "state_bytes", "scratch_bytes", NULL};
static const char *const handler_members[] = {"kind", "least", "entry", "handle", "emits", "emit_count", NULL};
static const char *const emit_members[] = {"kind", "most", "entry", NULL};
static const char *const fold_members[] = {"kind", "least", "entry", "fold", NULL};
static const char *const selector_members[] = {"name", "offset", "bytes", "folds", "fold_count", NULL};
static const char *const read_members[] = {"selector", "bytes", NULL};

static const struct wiring_spec specs[WIRING_KINDS] = {
    [WIRING_APPLICATION] = {"ev_application", application_members, WIRING_APPLICATION},
    [WIRING_SYSTEM] = {"ev_system", system_members, WIRING_SYSTEM},
    [WIRING_SYSTEMS] = {"ev_system", systems_members, WIRING_SYSTEM},
    [WIRING_SUBSYSTEMS] = {"ev_subsystem", subsystem_members, WIRING_SUBSYSTEMS},
    [WIRING_INSTANCES] = {"ev_instance", instance_members, WIRING_INSTANCES},
    [WIRING_BINDS] = {"ev_bind", bind_members, WIRING_BINDS},
    [WIRING_KIND_REFS] = {"ev_kind_ref", kind_ref_members, WIRING_KIND_REFS},
    [WIRING_ROUTES] = {"ev_route", route_members, WIRING_ROUTES},
    [WIRING_MODULE] = {"ev_module", module_members, WIRING_MODULE},
    [WIRING_HANDLERS] = {"ev_handler", handler_members, WIRING_HANDLERS},
    [WIRING_EMITS] = {"ev_emit", emit_members, WIRING_EMITS},
    [WIRING_FOLDS] = {"ev_fold", fold_members, WIRING_FOLDS},
    [WIRING_SELECTORS] = {"ev_selector", selector_members, WIRING_SELECTORS},
    [WIRING_READS] = {"ev_read", read_members, WIRING_READS},
};

const char *wiring_type_word(enum wiring_kind kind)
{
    return specs[kind].type;
}

size_t wiring_member_count(enum wiring_kind kind)
{
    size_t count = 0;
    while (specs[kind].members[count] != NULL) {
        count++;
    }
    return count;
}

const char *wiring_member_name(enum wiring_kind kind, size_t member)
{
    return specs[kind].members[member];
}

enum wiring_kind wiring_row_kind(enum wiring_kind kind)
{
    return specs[kind].row;
}

void wiring_finding(struct wiring_scan *scan, const char *rule, struct text object, struct text detail)
{
    scan->catalog.current = object;
    scan->catalog.current_index = SIZE_MAX;
    catalog_finding(&scan->catalog, rule, text_of(""), detail);
}

struct text wiring_span_text(struct wiring_scan *scan, size_t unit, struct catalog_span span)
{
    return catalog_span_text(scan->catalog.work.arena, &scan->catalog.units[unit].source, span);
}

static struct text member_name(const struct catalog_source *source, struct catalog_span part)
{
    struct text name = {"", 0};
    for (size_t index = part.start; index < part.end; index++) {
        if (catalog_token_kind_is(source, index, CATALOG_NAME)) {
            name = source->tokens[index].text;
        }
        if (catalog_token_is(source, index, "[")) {
            break;
        }
    }
    return name;
}

static bool members_match(struct wiring_scan *scan, size_t unit, const struct catalog_layout *layout, enum wiring_kind kind)
{
    const struct catalog_source *source = &scan->catalog.units[unit].source;
    struct list parts = {NULL, 0, 0};
    catalog_split_members(scan->catalog.work.arena, source, (struct catalog_span){layout->body, layout->end}, &parts);
    const struct catalog_span *spans = parts.items;
    bool same = parts.count == wiring_member_count(kind);
    for (size_t member = 0; same && member < parts.count; member++) {
        same = text_is(member_name(source, spans[member]), specs[kind].members[member]);
    }
    return same;
}

void wiring_contract_checks(struct wiring_scan *scan, size_t unit)
{
    for (size_t kind = 0; kind < WIRING_KINDS; kind++) {
        if (kind == WIRING_SYSTEMS) {
            continue;
        }
        const struct catalog_layout *layout = catalog_layout_named(&scan->catalog, unit, text_of(specs[kind].type));
        if (layout == NULL || !members_match(scan, unit, layout, (enum wiring_kind)kind)) {
            wiring_finding(scan, "contract-form", text_of(specs[kind].type), text_of("the members are not the contract's, in its order"));
        }
    }
}
