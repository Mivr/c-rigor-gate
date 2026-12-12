#include "policy.h"

#include "file_io.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "toml_read.h"

#include <stdlib.h>
#include <string.h>

static const char *const top_keys[] = {"global", "module", "sim", "soak"};
static const char *const global_keys[] = {"deny", "trusted", "cast_module", "allow_unions"};

void policy_why(const struct policy_reader *reader, struct buffer *why, const char *first, struct text second)
{
    buffer_start(why, reader->arena);
    buffer_add_string(why, first);
    buffer_add_text(why, second);
}

bool policy_fail(const struct policy_reader *reader, struct buffer *why)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "policy: ");
    buffer_add_text(&message, buffer_text(why));
    return failure_raise(reader->failure, "InternalError", buffer_text(&message));
}

static bool fail_literal(const struct policy_reader *reader, const char *why)
{
    struct buffer message;
    policy_why(reader, &message, why, text_of(""));
    return policy_fail(reader, &message);
}

struct names_rule {
    struct text where;
    const struct regex *pattern;
};

static bool names_with(const struct policy_reader *reader, const struct json_value *value, struct names_rule rule,
                       struct text_set *set)
{
    enum pycheck_names found = pycheck_names(reader->arena, value, rule.pattern, set);
    if (found == PYCHECK_NAMES_VALID) {
        return true;
    }
    struct buffer why;
    policy_why(reader, &why, "", rule.where);
    buffer_add_string(&why, found == PYCHECK_NAMES_INVALID ? " must be a list of valid names" : " has duplicates");
    return policy_fail(reader, &why);
}

bool policy_names(const struct policy_reader *reader, const struct json_value *value, struct text where, struct text_set *set)
{
    return names_with(reader, value, (struct names_rule){where, &reader->symbol}, set);
}

bool policy_label_names(const struct policy_reader *reader, const struct json_value *value, struct text where, struct text_set *set)
{
    return names_with(reader, value, (struct names_rule){where, &reader->label}, set);
}

static bool only(const struct policy_reader *reader, const char *where, const struct json_value *table, struct name_list keys)
{
    if (pycheck_only_keys(table, keys)) {
        return true;
    }
    struct buffer why;
    policy_why(reader, &why, where, text_of(" may only contain "));
    pycheck_sorted_names(&why, keys);
    return policy_fail(reader, &why);
}

static bool policy_read_toml(struct arena *arena, const char *path, struct json_value **document, struct failure *failure)
{
    struct text bytes;
    struct failure inner;
    failure_clear(&inner);
    if (!file_read(arena, path, &bytes, failure)) {
        return false;
    }
    if (toml_parse(arena, bytes, document, &inner)) {
        return true;
    }
    if (!failure_is_value_error(&inner)) {
        return failure_raise(failure, inner.kind, inner.message);
    }
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, path);
    buffer_add_string(&message, " is not valid TOML: ");
    buffer_add_text(&message, inner.message);
    return failure_raise(failure, "InternalError", buffer_text(&message));
}

static const struct json_value *empty_table(struct arena *arena)
{
    return json_new(arena, JSON_OBJECT);
}

static const struct json_value *empty_list(struct arena *arena)
{
    return json_new(arena, JSON_ARRAY);
}

static const struct json_value *value_or(const struct json_value *table, const char *key, const struct json_value *absent)
{
    const struct json_value *value = json_get_literal(table, key);
    return value != NULL ? value : absent;
}

static bool unions_listed(const struct json_value *unions, const struct json_value *tables)
{
    if (unions->kind != JSON_ARRAY) {
        return false;
    }
    for (size_t i = 0; i < unions->count; i++) {
        if (unions->items[i]->kind != JSON_STRING || json_get(tables, unions->items[i]->string) == NULL) {
            return false;
        }
    }
    return true;
}

static bool cast_module_listed(const struct policy_reader *reader, const struct json_value *global, const struct json_value *tables)
{
    const struct json_value *cast = json_get_literal(global, "cast_module");
    if (cast == NULL) {
        return true;
    }
    if (cast->kind == JSON_ARRAY || cast->kind == JSON_OBJECT) {
        struct buffer message;
        buffer_start(&message, reader->arena);
        buffer_add_string(&message, "unhashable type: '");
        buffer_add_string(&message, json_type_name(cast));
        buffer_add_byte(&message, '\'');
        return failure_raise(reader->failure, "TypeError", buffer_text(&message));
    }
    if (cast->kind == JSON_STRING && json_get(tables, cast->string) != NULL) {
        return true;
    }
    return fail_literal(reader, "[global] cast_module must name a listed module");
}

static bool deny_and_trusted(const struct policy_reader *reader, const struct json_value *global, struct policy *policy)
{
    if (json_get_literal(global, "deny") == NULL) {
        return fail_literal(reader, "[global] needs `deny`");
    }
    return policy_names(reader, json_get_literal(global, "deny"), text_of("[global] deny"), &policy->deny) &&
           policy_label_names(reader, value_or(global, "trusted", empty_list(reader->arena)), text_of("[global] trusted"),
                              &policy->trusted);
}

static bool global_section(const struct policy_reader *reader, const struct json_value *document, struct policy *policy,
                           const struct json_value **tables)
{
    const struct json_value *global = json_get_literal(document, "global");
    struct name_list keys = {global_keys, 4};
    if (!only(reader, "[global]", global, keys)) {
        return false;
    }
    if (!deny_and_trusted(reader, global, policy)) {
        return false;
    }
    *tables = value_or(document, "module", empty_table(reader->arena));
    if ((*tables)->kind != JSON_OBJECT) {
        return fail_literal(reader, "[module] must be a table of tables");
    }
    if (!unions_listed(value_or(global, "allow_unions", empty_list(reader->arena)), *tables)) {
        return fail_literal(reader, "[global] allow_unions must list listed modules");
    }
    return cast_module_listed(reader, global, *tables);
}

static int compare_modules(const void *left, const void *right)
{
    return text_compare(((const struct policy_module *)left)->label, ((const struct policy_module *)right)->label);
}

static bool parse_modules(const struct policy_reader *reader, const struct json_value *tables, struct policy *policy)
{
    policy->modules = arena_allocate(reader->arena, (tables->count + 1) * sizeof *policy->modules);
    policy->module_count = 0;
    for (size_t i = 0; i < tables->count; i++) {
        struct text label = tables->members[i].key;
        if (!regex_fullmatch(&reader->label, label)) {
            struct buffer why;
            policy_why(reader, &why, "bad module label ", text_of(""));
            pyrepr_text(&why, label);
            return policy_fail(reader, &why);
        }
        if (!policy_module_parse(reader, label, tables->members[i].value, &policy->modules[policy->module_count++])) {
            return false;
        }
    }
    qsort(policy->modules, policy->module_count, sizeof *policy->modules, compare_modules);
    return true;
}

static bool trusted_not_listed(const struct policy_reader *reader, const struct policy *policy)
{
    struct text *both = arena_allocate(reader->arena, (policy->trusted.count + 1) * sizeof *both);
    size_t count = 0;
    for (size_t i = 0; i < policy->trusted.count; i++) {
        if (policy_module_find(policy, policy->trusted.items[i]) != NULL) {
            both[count++] = policy->trusted.items[i];
        }
    }
    if (count == 0) {
        return true;
    }
    struct buffer why;
    policy_why(reader, &why, "a module cannot be both trusted and listed: ", text_of(""));
    pycheck_texts(&why, both, count);
    return policy_fail(reader, &why);
}

static void obsolete_carriers(struct arena *arena, const struct json_value *tables, struct policy *policy)
{
    policy->obsolete.items = arena_allocate(arena, (tables->count + 1) * sizeof *policy->obsolete.items);
    policy->obsolete.count = 0;
    for (size_t i = 0; i < policy->module_count; i++) {
        struct json_value *table = json_get(tables, policy->modules[i].label);
        struct json_value *level = json_get_literal(table, "level");
        if (level != NULL) {
            struct labelled_value carrier = {policy->modules[i].label, level};
            policy->obsolete.items[policy->obsolete.count++] = carrier;
        }
    }
}

static bool compile_patterns(struct arena *arena, struct policy_reader *reader)
{
    return regex_compile(arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &reader->label) &&
           regex_compile(arena, "[A-Za-z0-9_.$@]+", &reader->symbol) && regex_compile(arena, "[a-z][a-z0-9_]*", &reader->perf_name);
}

bool policy_load(struct arena *arena, const char *path, struct policy *policy, struct failure *failure)
{
    struct policy_reader reader;
    memset(&reader, 0, sizeof reader);
    reader.arena = arena;
    reader.failure = failure;
    struct json_value *document = NULL;
    const struct json_value *tables = NULL;
    struct name_list keys = {top_keys, 4};
    if (!compile_patterns(arena, &reader) || !policy_read_toml(arena, path, &document, failure) ||
        !only(&reader, "top level", document, keys) || !global_section(&reader, document, policy, &tables)) {
        return false;
    }
    reader.deny = policy->deny;
    reader.modules = tables;
    if (!parse_modules(&reader, tables, policy) || !trusted_not_listed(&reader, policy)) {
        return false;
    }
    policy->has_ram_budget = false;
    policy->ram_budget.count = 0;
    obsolete_carriers(arena, tables, policy);
    return true;
}

const struct policy_module *policy_module_find(const struct policy *policy, struct text label)
{
    struct policy_module key;
    memset(&key, 0, sizeof key);
    key.label = label;
    return policy->module_count == 0 ? NULL : bsearch(&key, policy->modules, policy->module_count, sizeof key, compare_modules);
}
