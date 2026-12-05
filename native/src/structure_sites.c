#include "structure_data.h"

#include "buffer.h"
#include "pyrepr.h"

static const char *const conversion_keys[] = {"file", "line", "kind", "types"};
static const char *const conversion_kinds[] = {"cast", "union", "copy", "vararg"};
static const char *const site_keys[] = {"file", "line"};
static const char *const ref_keys[] = {"to", "file", "line"};
static const char *const type_key[] = {"type"};

static bool conversion_types(const struct facts_reader *reader, struct json_value *types, struct structure_conversion *parsed)
{
    parsed->typed = types->kind != JSON_NULL;
    parsed->type_count = 0;
    if (!parsed->typed) {
        return true;
    }
    if (!structure_list(reader, types, "conversion types")) {
        return false;
    }
    parsed->types = arena_allocate(reader->arena, (types->count + 1) * sizeof *parsed->types);
    for (size_t i = 0; i < types->count; i++) {
        const struct text *type = NULL;
        if (!structure_type(reader, types->items[i], "conversion type", &type)) {
            return false;
        }
        if (type == NULL) {
            return facts_fail(reader, "a conversion type is null");
        }
        parsed->types[parsed->type_count++] = *type;
    }
    return true;
}

static bool parse_conversion(const struct facts_reader *reader, const struct json_value *entry, struct structure_conversion *parsed)
{
    struct name_list keys = {conversion_keys, 4};
    if (!structure_exact(reader, entry, keys, "conversion")) {
        return false;
    }
    const struct json_value *kind = json_get_literal(entry, "kind");
    struct name_list kinds = {conversion_kinds, 4};
    if (kind->kind != JSON_STRING || !pycheck_name_in(kind->string, kinds)) {
        struct buffer message;
        buffer_start(&message, reader->arena);
        buffer_add_string(&message, "bad conversion kind ");
        pyrepr_value(&message, kind);
        return facts_fail_text(reader, buffer_text(&message));
    }
    parsed->kind = kind->string;
    return conversion_types(reader, json_get_literal(entry, "types"), parsed) &&
           structure_text(reader, json_get_literal(entry, "file"), "conversion file", &parsed->file) &&
           facts_natural(reader, json_get_literal(entry, "line"), "line", &parsed->line);
}

bool structure_conversions(const struct facts_reader *reader, const struct json_value *value, struct structure_conversions *found)
{
    found->count = 0;
    found->items = NULL;
    found->present = value != NULL && value->kind != JSON_NULL;
    if (!found->present) {
        return true;
    }
    if (!structure_list(reader, value, "conversions")) {
        return false;
    }
    found->items = arena_allocate(reader->arena, (value->count + 1) * sizeof *found->items);
    for (size_t i = 0; i < value->count; i++) {
        if (!parse_conversion(reader, value->items[i], &found->items[i])) {
            return false;
        }
        found->count++;
    }
    return true;
}

static bool parse_site(const struct facts_reader *reader, const struct json_value *entry, bool reference, struct structure_site *site)
{
    struct key_spec spec = {{reference ? ref_keys : site_keys, reference ? 3 : 2}, {type_key, 1}, reference ? "refs" : "indirect"};
    if (!structure_optional(reader, entry, &spec)) {
        return false;
    }
    site->target.bytes = "";
    site->target.length = 0;
    if (reference && !structure_text(reader, json_get_literal(entry, "to"), spec.what, &site->target)) {
        return false;
    }
    const char *type_what = reference ? "refs type" : "indirect type";
    return structure_text(reader, json_get_literal(entry, "file"), spec.what, &site->file) &&
           facts_natural(reader, json_get_literal(entry, "line"), spec.what, &site->line) &&
           structure_type(reader, json_get_literal(entry, "type"), type_what, &site->type);
}

bool structure_sites(const struct facts_reader *reader, const struct json_value *value, bool reference, struct structure_sites *sites)
{
    sites->count = 0;
    if (!structure_list(reader, value, reference ? "refs" : "indirect")) {
        return false;
    }
    sites->items = arena_allocate(reader->arena, (value->count + 1) * sizeof *sites->items);
    for (size_t i = 0; i < value->count; i++) {
        if (!parse_site(reader, value->items[i], reference, &sites->items[i])) {
            return false;
        }
        sites->count++;
    }
    return true;
}
