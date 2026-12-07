#include "wiring.h"

static const char application_word[] = "ev_application";

static bool is_struct_body(const struct catalog_source *source, size_t index)
{
    size_t open = index;
    size_t depth = 0;
    while (open > 0) {
        open--;
        if (catalog_token_is(source, open, "}")) {
            depth++;
        } else if (catalog_token_is(source, open, "{") && depth-- == 0) {
            break;
        }
    }
    bool tagged = catalog_token_kind_is(source, open - 1, CATALOG_NAME) && catalog_token_is(source, open - 2, "struct");
    return catalog_token_is(source, open, "{") && (catalog_token_is(source, open - 1, "struct") || tagged);
}

static bool is_tag(const struct catalog_source *source, size_t start, size_t index)
{
    bool defining = start < index && catalog_token_is(source, index + 1, "{");
    bool declared = start < index && catalog_token_is(source, start - 1, "typedef") && catalog_token_is(source, index + 1, application_word) &&
                    catalog_token_is(source, index + 2, ";");
    return defining || declared;
}

static bool is_contract(const struct catalog_source *source, size_t start, size_t index)
{
    bool closing = catalog_token_is(source, index - 1, "}") && catalog_token_is(source, index + 1, ";");
    bool named = catalog_token_is(source, index - 1, application_word) && catalog_token_is(source, index - 2, "struct") &&
                 catalog_token_is(source, index - 3, "typedef") && catalog_token_is(source, index + 1, ";");
    return closing || named || is_tag(source, start, index);
}

static bool is_pointer_declarator(const struct catalog_source *source, size_t index, size_t *after)
{
    size_t name = index + 2;
    if (!catalog_token_is(source, index + 1, "*")) {
        return false;
    }
    name += catalog_token_is(source, name, "const") ? 1 : 0;
    *after = name + 1;
    return catalog_token_kind_is(source, name, CATALOG_NAME);
}

static bool is_reference(const struct catalog_unit *owner, size_t start, size_t index)
{
    const struct catalog_source *source = &owner->source;
    size_t after = 0;
    if (!catalog_token_is(source, start - 1, "const") || !is_pointer_declarator(source, index, &after)) {
        return false;
    }
    bool parameter = (catalog_token_is(source, start - 2, "(") || catalog_token_is(source, start - 2, ",")) &&
                     (catalog_token_is(source, after, ")") || catalog_token_is(source, after, ","));
    bool member = owner->depths[index] > 0 && catalog_token_is(source, after, ";") && is_struct_body(source, start - 1);
    return parameter || member;
}

static bool is_extern(const struct catalog_source *source, size_t start, size_t index)
{
    return catalog_token_is(source, start - 1, "const") && catalog_token_is(source, start - 2, "extern") &&
           catalog_token_kind_is(source, index + 1, CATALOG_NAME) && catalog_token_is(source, index + 2, ";");
}

static bool allowed(struct wiring_scan *scan, size_t unit, size_t index)
{
    const struct catalog_unit *owner = &scan->catalog.units[unit];
    size_t start = catalog_token_is(&owner->source, index - 1, "struct") ? index - 1 : index;
    if (wiring_is_object_at(scan, unit, index + 1)) {
        return start == index;
    }
    return is_contract(&owner->source, start, index) || is_extern(&owner->source, start, index) || is_reference(owner, start, index);
}

static bool names_application(const struct wiring_scan *scan, const struct catalog_source *source, size_t from, size_t end)
{
    const struct wiring_object *objects = scan->objects.items;
    for (size_t index = from; index < end && index < source->count; index++) {
        for (size_t object = 0; object < scan->objects.count; object++) {
            bool named = objects[object].kind == WIRING_APPLICATION && text_equal(objects[object].name, source->tokens[index].text);
            if (named) {
                return true;
            }
        }
    }
    return false;
}

static bool copies_application(const struct wiring_scan *scan, const struct catalog_source *source, size_t index)
{
    bool typed = catalog_token_is(source, index, "typeof") || catalog_token_is(source, index, "__typeof__") ||
                 catalog_token_is(source, index, "__typeof");
    if (typed && catalog_token_is(source, index + 1, "(")) {
        return names_application(scan, source, index + 2, catalog_matching(source, index + 1));
    }
    if (!catalog_token_is(source, index, "__auto_type")) {
        return false;
    }
    size_t end = index;
    while (end < source->count && !catalog_token_is(source, end, ";")) {
        end++;
    }
    return names_application(scan, source, index + 1, end);
}

void wiring_uses_check(struct wiring_scan *scan, size_t unit)
{
    const struct catalog_source *source = &scan->catalog.units[unit].source;
    for (size_t index = 0; index < source->count; index++) {
        bool stray = catalog_token_is(source, index, application_word) ? !allowed(scan, unit, index) : copies_application(scan, source, index);
        if (stray) {
            struct catalog_span around = {index > 2 ? index - 2 : 0, index + 3 < source->count ? index + 3 : source->count};
            wiring_finding(scan, "declaration-form", text_of(application_word), wiring_span_text(scan, unit, around));
        }
    }
}
