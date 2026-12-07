#include "buckfiles.h"

#include <string.h>

typedef bool value_check(const struct buck_patterns *patterns, const struct py_node *node);

struct value_rule {
    const char *macro;
    const char *argument;
    value_check *check;
};

static bool is_constant(const struct py_node *node, enum py_constant constant)
{
    return node != NULL && node->kind == PY_CONSTANT && node->detail == (int)constant;
}

bool buck_is_string(const struct py_node *node)
{
    return is_constant(node, PY_CONSTANT_STR);
}

bool buck_is_string_list(const struct py_node *node)
{
    if (node->kind != PY_LIST) {
        return false;
    }
    for (size_t i = 0; i < node->count; i++) {
        if (!buck_is_string(node->items[i])) {
            return false;
        }
    }
    return true;
}

size_t buck_positional(const struct py_node *call)
{
    return call->split;
}

size_t buck_keyword_count(const struct py_node *call)
{
    return call->count - 1 - call->split;
}

const struct py_node *buck_keyword_at(const struct py_node *call, size_t index)
{
    return call->items[1 + call->split + index];
}

bool buck_name_is(const struct py_node *node, const char *name)
{
    return node->kind == PY_NAME && text_is(node->text, name);
}

static bool string_value(const struct buck_patterns *patterns, const struct py_node *node)
{
    (void)patterns;
    return buck_is_string(node);
}

static bool string_list(const struct buck_patterns *patterns, const struct py_node *node)
{
    (void)patterns;
    return buck_is_string_list(node);
}

static bool int_value(const struct buck_patterns *patterns, const struct py_node *node)
{
    (void)patterns;
    return is_constant(node, PY_CONSTANT_INT);
}

static bool bool_value(const struct buck_patterns *patterns, const struct py_node *node)
{
    (void)patterns;
    return is_constant(node, PY_CONSTANT_TRUE) || is_constant(node, PY_CONSTANT_FALSE);
}

static bool string_dict_of(const struct buck_patterns *patterns, const struct py_node *node, value_check *check)
{
    if (node->kind != PY_DICT) {
        return false;
    }
    for (size_t i = 0; i < node->count; i++) {
        bool is_key = i < node->split;
        if (is_key ? !buck_is_string(node->items[i]) : !check(patterns, node->items[i])) {
            return false;
        }
    }
    return true;
}

static bool string_dict(const struct buck_patterns *patterns, const struct py_node *node)
{
    return string_dict_of(patterns, node, string_value);
}

static bool int_dict(const struct buck_patterns *patterns, const struct py_node *node)
{
    return string_dict_of(patterns, node, int_value);
}

static bool string_list_dict(const struct buck_patterns *patterns, const struct py_node *node)
{
    return string_dict_of(patterns, node, string_list);
}

static bool int_dict_dict(const struct buck_patterns *patterns, const struct py_node *node)
{
    return string_dict_of(patterns, node, int_dict);
}

static bool receiver_leaf(const struct buck_patterns *patterns, const struct py_node *node)
{
    return buck_is_string(node) || bool_value(patterns, node) || buck_is_string_list(node) || string_dict(patterns, node);
}

static bool receivers(const struct buck_patterns *patterns, const struct py_node *node)
{
    if (node->kind != PY_LIST) {
        return false;
    }
    for (size_t i = 0; i < node->count; i++) {
        if (!string_dict_of(patterns, node->items[i], receiver_leaf)) {
            return false;
        }
    }
    return true;
}

static bool so_label(const struct buck_patterns *patterns, const struct py_node *node)
{
    if (!buck_is_string(node) || !regex_fullmatch(&patterns->so_label, node->text)) {
        return false;
    }
    for (size_t i = 0; i + 1 < node->text.length; i++) {
        if (node->text.bytes[i] == '_' && node->text.bytes[i + 1] == '_') {
            return false;
        }
    }
    return true;
}

static const struct value_rule value_rules[] = {
    {"c_catalog", "po", string_list_dict},
    {"c_catalog", "names", string_dict},
    {"c_embed", "max_bytes", int_value},
    {"c_fuzz", "runs", int_value},
    {"c_sim", "seeds", int_value},
    {"c_sim", "run_ms", int_value},
    {"c_sim", "shards", int_value},
    {"c_embed", "nul", bool_value},
    {"c_test", "threads", bool_value},
    {"c_embed", "src", string_value},
    {"c_embed", "symbol", string_value},
    {"c_enum", "symbol", string_value},
    {"c_enum", "values", int_dict},
    {"c_event_module", "module", string_value},
    {"c_event_module", "state", string_value},
    {"c_event_module", "scratch", string_value},
    {"c_event_module", "catalogs", string_list_dict},
    {"c_event_module", "selectors", string_list_dict},
    {"c_event_module", "reads", string_list_dict},
    {"c_event_module", "handles", int_dict_dict},
    {"c_wasm", "stack_bytes", int_value},
    {"c_wasm", "memory_pages", int_value},
    {"c_wasm", "exports", string_list},
    {"c_apk", "version_code", int_value},
    {"c_apk", "receivers", receivers},
    {"c_apk", "exclude_from_recents", bool_value},
    {"c_apk", "application_class", string_value},
    {"c_apk", "launch_mode", string_value},
    {"c_apk", "lock_task_mode", string_value},
    {"c_apk", "soft_input_mode", string_value},
    {"c_apk", "so", so_label},
};

static bool glob_patterns(const struct buck_patterns *patterns, const struct py_node *list)
{
    if (list->kind != PY_LIST || list->count == 0) {
        return false;
    }
    for (size_t i = 0; i < list->count; i++) {
        if (!buck_is_string(list->items[i]) || !regex_fullmatch(&patterns->glob, list->items[i]->text)) {
            return false;
        }
    }
    return true;
}

static bool is_glob(const struct buck_patterns *patterns, const struct py_node *node)
{
    return node->kind == PY_CALL && buck_name_is(node->items[0], "glob") && buck_keyword_count(node) == 0 &&
           buck_positional(node) == 1 && glob_patterns(patterns, node->items[1]);
}

static bool nonempty_strings(const struct py_node *node)
{
    return node->kind == PY_LIST && node->count > 0 && buck_is_string_list(node);
}

static bool is_glob_value(const struct buck_patterns *patterns, const struct py_node *node)
{
    if (is_glob(patterns, node)) {
        return true;
    }
    if (node->kind != PY_BIN_OP || node->detail != PY_ADD) {
        return false;
    }
    const struct py_node *left = node->items[0];
    const struct py_node *right = node->items[1];
    return (nonempty_strings(left) || nonempty_strings(right)) && (is_glob(patterns, left) || is_glob(patterns, right));
}

static bool globbed(struct text macro, struct text argument)
{
    bool library = text_is(macro, "c_library") || text_is(macro, "c_binary") || text_is(macro, "c_test");
    return library && (text_is(argument, "srcs") || text_is(argument, "headers"));
}

bool buck_value_ok(const struct buck_patterns *patterns, struct text macro, const struct py_node *keyword)
{
    const struct py_node *node = keyword->items[0];
    for (size_t i = 0; i < sizeof value_rules / sizeof value_rules[0]; i++) {
        if (text_is(macro, value_rules[i].macro) && text_is(keyword->text, value_rules[i].argument)) {
            return value_rules[i].check(patterns, node);
        }
    }
    if (buck_is_string(node) || buck_is_string_list(node)) {
        return true;
    }
    return globbed(macro, keyword->text) && is_glob_value(patterns, node);
}
