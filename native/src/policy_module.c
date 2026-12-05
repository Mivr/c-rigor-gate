#include "policy.h"

#include "facts.h"
#include "pycheck.h"

const char *const policy_guarded_builtins[] = {"__builtin_trap", "__builtin_unreachable", "__builtin_debugtrap",
                                               "__atomic_load_n", "__atomic_store_n"};
const char *const policy_guarded_extensions[] = {"register", "restrict", "noreturn", "static_array", "packed",
                                                 "aligned", "cleanup", "typeof", "auto_type"};
static const char *const module_keys[] = {"allow", "deny_exempt", "allow_builtins", "allow_extensions", "third_party",
                                          "level", "exports", "impl", "allow_mutable_data", "owns_ui_objects", "perf",
                                          "system_libs", "profile", "fuzz", "fuzz_runs", "guards", "callbacks"};

struct module_parse {
    const struct policy_reader *reader;
    struct text label;
    const struct json_value *table;
    struct policy_module *module;
};

static struct text where_of(const struct module_parse *parse, const char *key)
{
    struct buffer where;
    policy_why(parse->reader, &where, "module ", parse->label);
    buffer_add_byte(&where, ' ');
    buffer_add_string(&where, key);
    return buffer_text(&where);
}

static bool fail_labelled(const struct module_parse *parse, const char *before, const char *after)
{
    struct buffer why;
    policy_why(parse->reader, &why, before, parse->label);
    buffer_add_string(&why, after);
    return policy_fail(parse->reader, &why);
}

static bool flag(const struct module_parse *parse, const char *key, bool *value)
{
    const struct json_value *found = json_get_literal(parse->table, key);
    if (found != NULL && found->kind != JSON_TRUE && found->kind != JSON_FALSE) {
        struct buffer why;
        policy_why(parse->reader, &why, "", parse->label);
        buffer_add_byte(&why, ' ');
        buffer_add_string(&why, key);
        buffer_add_string(&why, " must be true or false");
        return policy_fail(parse->reader, &why);
    }
    *value = found != NULL && found->kind == JSON_TRUE;
    return true;
}

static bool names(const struct module_parse *parse, const char *key, struct text_set *set)
{
    const struct json_value *value = json_get_literal(parse->table, key);
    const struct json_value *list = value != NULL ? value : json_new(parse->reader->arena, JSON_ARRAY);
    return policy_names(parse->reader, list, where_of(parse, key), set);
}

static bool exempt_denied(const struct module_parse *parse)
{
    struct text_set outside = text_set_minus(parse->reader->arena, &parse->module->deny_exempt, &parse->reader->deny);
    if (outside.count == 0) {
        return true;
    }
    struct buffer why;
    policy_why(parse->reader, &why, "", parse->label);
    buffer_add_string(&why, " deny_exempt names symbols that are not denied: ");
    pycheck_texts(&why, outside.items, outside.count);
    return policy_fail(parse->reader, &why);
}

static bool within(const struct module_parse *parse, const struct text_set *set, const char *const *allowed, size_t count)
{
    struct text_set whole = text_set_of_literals(parse->reader->arena, allowed, count);
    return text_set_is_subset(set, &whole);
}

static bool guards_count(const struct module_parse *parse)
{
    const struct json_value *guards = json_get_literal(parse->table, "guards");
    if (guards == NULL || json_is_natural(guards)) {
        return true;
    }
    return fail_labelled(parse, "module ", ": guards must be a non-negative integer");
}

static bool extension_list(const struct module_parse *parse)
{
    struct policy_module *module = parse->module;
    if (!names(parse, "allow_extensions", &module->allow_extensions)) {
        return false;
    }
    if (!within(parse, &module->allow_extensions, policy_guarded_extensions, POLICY_GUARDED_EXTENSION_COUNT)) {
        return fail_labelled(parse, "", " allow_extensions may only name ['register', 'restrict', 'noreturn', 'static_array', "
                                        "'packed', 'aligned', 'cleanup', 'typeof', 'auto_type']");
    }
    return true;
}

static bool symbol_lists(const struct module_parse *parse)
{
    struct policy_module *module = parse->module;
    const struct json_value *exports = json_get_literal(parse->table, "exports");
    module->has_exports = exports != NULL;
    if (exports != NULL && !names(parse, "exports", &module->exports)) {
        return false;
    }
    if (!names(parse, "deny_exempt", &module->deny_exempt) || !exempt_denied(parse) ||
        !names(parse, "allow_builtins", &module->allow_builtins)) {
        return false;
    }
    if (!within(parse, &module->allow_builtins, policy_guarded_builtins, POLICY_GUARDED_BUILTIN_COUNT)) {
        return fail_labelled(parse, "", " allow_builtins names unguarded builtins");
    }
    return extension_list(parse);
}

static bool library_lists(const struct module_parse *parse)
{
    struct policy_module *module = parse->module;
    const struct json_value *third = json_get_literal(parse->table, "third_party");
    const struct json_value *list = third != NULL ? third : json_new(parse->reader->arena, JSON_ARRAY);
    if (!policy_label_names(parse->reader, list, where_of(parse, "third_party"), &module->third_party) ||
        !names(parse, "system_libs", &module->system_libs)) {
        return false;
    }
    if (!within(parse, &module->system_libs, facts_system_libs, FACTS_SYSTEM_LIB_COUNT)) {
        return fail_labelled(parse, "", " system_libs may only name ['pthread', 'X11', 'android', 'log']");
    }
    return names(parse, "allow", &module->allow) && guards_count(parse);
}

bool policy_module_parse(const struct policy_reader *reader, struct text label, const struct json_value *table,
                         struct policy_module *module)
{
    struct module_parse parse = {reader, label, table, module};
    struct name_list keys = {module_keys, 17};
    module->label = label;
    if (!pycheck_only_keys(table, keys)) {
        struct buffer why;
        policy_why(reader, &why, "module ", label);
        buffer_add_string(&why, " may only contain ");
        pycheck_sorted_names(&why, keys);
        return policy_fail(reader, &why);
    }
    return policy_perf_parse(reader, label, table) && flag(&parse, "allow_mutable_data", &module->allow_mutable_data) &&
           flag(&parse, "owns_ui_objects", &module->owns_ui_objects) && symbol_lists(&parse) && library_lists(&parse);
}
