#include "structure_data.h"

#include "buffer.h"

static const char *const call_keys[] = {"to", "fp_args", "line"};
static const char *const vendor_keys[] = {"lib", "passes", "opaque"};
static const char *const function_keys[] = {"name", "key", "static", "file", "line", "end_line", "body_lines", "split", "macro",
                                            "params", "nesting", "cyclomatic", "statements", "calls", "indirect", "refs"};
static const char *const function_type_keys[] = {"type", "conversions", "pointer_casts", "int_casts", "unions", "side_effects", "plain_chars", "extensions"};

static bool vendor_extra(const struct facts_reader *reader, const struct json_value *entry, size_t *count)
{
    struct text present[3];
    *count = 0;
    for (size_t i = 0; i < 3; i++) {
        if (json_get_literal(entry, vendor_keys[i]) != NULL) {
            present[(*count)++] = text_of(vendor_keys[i]);
        }
    }
    if (*count == 0 || *count == 3) {
        return true;
    }
    text_sort(present, *count);
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "a call lists ");
    pycheck_texts(&message, present, *count);
    buffer_add_string(&message, ": lib, passes and opaque come together");
    return facts_fail_text(reader, buffer_text(&message));
}

static bool vendor_call(const struct facts_reader *reader, const struct json_value *entry, struct structure_vendor *vendor)
{
    const struct json_value *passes = json_get_literal(entry, "passes");
    if (!structure_list(reader, passes, "passes")) {
        return false;
    }
    vendor->passes = arena_allocate(reader->arena, (passes->count + 1) * sizeof *vendor->passes);
    vendor->pass_count = passes->count;
    for (size_t i = 0; i < passes->count; i++) {
        if (!structure_text(reader, passes->items[i], "passed function", &vendor->passes[i])) {
            return false;
        }
    }
    return structure_text(reader, json_get_literal(entry, "lib"), "lib", &vendor->lib) &&
           structure_boolean(reader, json_get_literal(entry, "opaque"), "opaque", &vendor->opaque);
}

static bool parse_call(const struct facts_reader *reader, const struct json_value *entry, struct structure_function *parsed)
{
    struct key_spec spec = {{call_keys, 3}, {vendor_keys, 3}, "call"};
    struct structure_call *call = &parsed->calls[parsed->call_count];
    struct structure_vendor *vendor = &parsed->vendor[parsed->vendor_count];
    size_t extra = 0;
    if (!structure_optional(reader, entry, &spec) || !structure_text(reader, json_get_literal(entry, "to"), "call target", &call->target) ||
        !structure_boolean(reader, json_get_literal(entry, "fp_args"), "fp_args", &call->fp_args) ||
        !facts_natural(reader, json_get_literal(entry, "line"), "call line", &vendor->line) || !vendor_extra(reader, entry, &extra)) {
        return false;
    }
    parsed->call_count++;
    vendor->target = call->target;
    if (extra == 0) {
        return true;
    }
    parsed->vendor_count++;
    return vendor_call(reader, entry, vendor);
}

static bool parse_calls(const struct facts_reader *reader, const struct json_value *calls, struct structure_function *parsed)
{
    parsed->call_count = 0;
    parsed->vendor_count = 0;
    if (!structure_list(reader, calls, "calls")) {
        return false;
    }
    parsed->calls = arena_allocate(reader->arena, (calls->count + 1) * sizeof *parsed->calls);
    parsed->vendor = arena_allocate(reader->arena, (calls->count + 1) * sizeof *parsed->vendor);
    for (size_t i = 0; i < calls->count; i++) {
        if (!parse_call(reader, calls->items[i], parsed)) {
            return false;
        }
    }
    return true;
}

static bool body_lines(const struct facts_reader *reader, const struct json_value *entry, struct structure_function *parsed)
{
    bool is_static = false;
    struct json_value *body = json_get_literal(entry, "body_lines");
    if (!structure_boolean(reader, json_get_literal(entry, "static"), "static", &is_static) ||
        !structure_boolean(reader, json_get_literal(entry, "split"), "split", &parsed->split)) {
        return false;
    }
    parsed->body_lines = body->kind == JSON_NULL ? NULL : body;
    if (parsed->split != (body->kind == JSON_NULL)) {
        return facts_fail(reader, "body_lines must be null exactly when the body is split");
    }
    if (parsed->split) {
        return true;
    }
    struct json_value *number = NULL;
    if (!facts_natural(reader, body, "body_lines", &number)) {
        return false;
    }
    return !json_number_equals(number, 0) || facts_fail(reader, "body_lines must be null exactly when the body is split");
}

static bool function_numbers(const struct facts_reader *reader, const struct json_value *entry, struct structure_function *parsed)
{
    return structure_text(reader, json_get_literal(entry, "name"), "function name", &parsed->name) &&
           structure_text(reader, json_get_literal(entry, "key"), "function key", &parsed->key) &&
           structure_text(reader, json_get_literal(entry, "file"), "function file", &parsed->file) &&
           facts_natural(reader, json_get_literal(entry, "line"), "line", &parsed->line) &&
           facts_natural(reader, json_get_literal(entry, "end_line"), "end_line", &parsed->end_line) &&
           structure_boolean(reader, json_get_literal(entry, "macro"), "macro", &parsed->macro) &&
           facts_natural(reader, json_get_literal(entry, "params"), "params", &parsed->params) &&
           facts_natural(reader, json_get_literal(entry, "nesting"), "nesting", &parsed->nesting) &&
           facts_natural(reader, json_get_literal(entry, "cyclomatic"), "cyclomatic", &parsed->cyclomatic) &&
           facts_natural(reader, json_get_literal(entry, "statements"), "statements", &parsed->statements);
}

static bool function_facts(const struct facts_reader *reader, const struct json_value *entry, struct structure_function *parsed)
{
    return structure_type(reader, json_get_literal(entry, "type"), "function type", &parsed->type) &&
           structure_conversions(reader, json_get_literal(entry, "conversions"), &parsed->conversions) &&
           structure_records(reader, json_get_literal(entry, "pointer_casts"), "pointer_casts", &parsed->pointer_casts) &&
           structure_records(reader, json_get_literal(entry, "int_casts"), "int_casts", &parsed->int_casts) &&
           structure_records(reader, json_get_literal(entry, "unions"), "unions", &parsed->unions) &&
           structure_records(reader, json_get_literal(entry, "side_effects"), "side_effects", &parsed->side_effects) &&
           structure_records(reader, json_get_literal(entry, "plain_chars"), "plain_chars", &parsed->plain_chars) &&
           structure_records(reader, json_get_literal(entry, "extensions"), "extensions", &parsed->extensions);
}

bool structure_parse_function(const struct facts_reader *reader, const struct json_value *entry, struct structure_function *parsed)
{
    struct key_spec spec = {{function_keys, 16}, {function_type_keys, 8}, "function"};
    return structure_optional(reader, entry, &spec) && body_lines(reader, entry, parsed) &&
           parse_calls(reader, json_get_literal(entry, "calls"), parsed) && function_numbers(reader, entry, parsed) &&
           structure_sites(reader, json_get_literal(entry, "indirect"), false, &parsed->indirect) &&
           structure_sites(reader, json_get_literal(entry, "refs"), true, &parsed->refs) && function_facts(reader, entry, parsed);
}
