#include "contract_uses.h"

#include "contract_types.h"
#include "expressions.h"
#include "sites.h"

#include <string.h>

enum contract_group { GROUP_NONE, GROUP_FUNCTION, GROUP_ENUMERATOR, GROUP_OTHER };

struct contract_scan {
    struct unit_scan *scan;
    struct text_set contract_files;
    struct text_set own_files;
    struct id_map declared;
    struct list typedefs;
    struct list tags;
    struct contract_names names;
    struct fact_rows found;
};

typedef void contract_visit(struct contract_scan *contract, const struct node *node);

static const char *const allowed_functions[] = {"ev_commit",      "ev_scratch",   "ev_view_tail", "ev_view_blob",
                                                "ev_view_system", "ev_view_base", "ev_time_known"};
static const char *const moving_operators[] = {"+", "-", "+=", "-=", "++", "--"};

static bool is_allowed_function(struct text name)
{
    for (size_t i = 0; i < sizeof allowed_functions / sizeof allowed_functions[0]; i++) {
        if (text_is(name, allowed_functions[i])) {
            return true;
        }
    }
    return false;
}

static struct unit_file *file_of(const struct node *node)
{
    if (node->begin.present && node->begin.expansion.file != NULL) {
        return node->begin.expansion.file;
    }
    return node->location.present ? node->location.expansion.file : NULL;
}

static bool file_in(const struct contract_scan *contract, const struct node *node, const struct text_set *files)
{
    struct unit_file *file = file_of(node);
    return file != NULL && text_set_has(files, unit_files_show(contract->scan->files, file));
}

static void add_use(struct contract_scan *contract, const struct node *node, const char *kind, struct text name)
{
    struct arena *arena = contract->found.arena;
    struct site site = site_of(contract->scan->files, node);
    struct json_value *fact = site_json(arena, &site);
    struct row_key key;
    json_put_literal(arena, fact, "kind", json_literal(arena, kind));
    json_put_literal(arena, fact, "name", json_string(arena, name));
    site_key(&key, arena, &site);
    row_key_text(&key, text_of(kind));
    row_key_text(&key, name);
    row_key_order_ends(&key);
    fact_rows_add(&contract->found, &key, fact);
}

static enum contract_group group_of(const struct node *node)
{
    switch (node->kind) {
    case KIND_FUNCTION:
        return GROUP_FUNCTION;
    case KIND_ENUMERATOR:
        return GROUP_ENUMERATOR;
    case KIND_VARIABLE:
    case KIND_FIELD:
    case KIND_TYPEDEF:
    case KIND_RECORD:
    case KIND_ENUM:
        return GROUP_OTHER;
    default:
        return GROUP_NONE;
    }
}

static void learn_name(struct contract_scan *contract, const struct node *node)
{
    struct arena *arena = contract->found.arena;
    if (node->kind == KIND_TYPEDEF) {
        list_add_text(arena, &contract->typedefs, node->name);
    } else if ((node->kind == KIND_RECORD || node->kind == KIND_ENUM) && node->name.length > 0) {
        list_add_text(arena, &contract->tags, node->name);
    }
}

static void learn(struct contract_scan *contract, const struct node *node)
{
    struct arena *arena = contract->found.arena;
    enum contract_group group = group_of(node);
    if (group == GROUP_NONE || node->identity == NAME_NONE) {
        return;
    }
    if (file_in(contract, node, &contract->contract_files)) {
        id_map_add(arena, &contract->declared, node->identity, (unsigned)group);
        learn_name(contract, node);
        return;
    }
    const unsigned *earlier = node->previous == NAME_NONE ? NULL : id_map_value(&contract->declared, node->previous);
    if (earlier == NULL) {
        return;
    }
    id_map_add(arena, &contract->declared, node->identity, *earlier);
    if (file_in(contract, node, &contract->own_files)) {
        add_use(contract, node, "redeclaration", node->name);
    }
}

static void judge_reference(struct contract_scan *contract, const struct node *node)
{
    const struct node *target = node->referenced;
    if (node->kind != KIND_DECLARATION_REFERENCE || target == NULL) {
        return;
    }
    const unsigned *group = id_map_value(&contract->declared, target->identity);
    if (group == NULL || *group == GROUP_ENUMERATOR) {
        return;
    }
    if (*group != GROUP_FUNCTION) {
        add_use(contract, node, "reference", target->name);
    } else if (!is_allowed_function(target->name)) {
        add_use(contract, node, "call", target->name);
    }
}

static bool is_open_node(const struct contract_scan *contract, const struct node *node)
{
    return contract_type_is_open(&contract->names, node->type) || contract_type_is_open(&contract->names, node->desugared_type);
}

static void judge_member(struct contract_scan *contract, const struct node *node)
{
    if (node->kind != KIND_MEMBER || !id_map_has(&contract->declared, node->member)) {
        return;
    }
    const struct node *base = node_first_child(node);
    if (base == NULL || !is_open_node(contract, base)) {
        add_use(contract, node, "member", node->name);
    }
}

static const char *not_pointer_kind(const struct node *node)
{
    switch (node->kind) {
    case KIND_TYPE_TRAIT:
        return "size";
    case KIND_COMPOUND_LITERAL:
    case KIND_INIT_LIST:
        return "literal";
    default:
        return "object";
    }
}

static struct contract_type_verdict first_verdict(const struct contract_names *names, const struct text *types, size_t count)
{
    struct contract_type_verdict verdict = {CONTRACT_TYPE_FINE, {"", 0}};
    for (size_t i = 0; i < count && verdict.use == CONTRACT_TYPE_FINE; i++) {
        verdict = contract_type_judge(names, types[i]);
    }
    return verdict;
}

static bool is_typed(const struct node *node)
{
    switch (node->kind) {
    case KIND_VARIABLE:
    case KIND_PARAMETER:
    case KIND_FIELD:
    case KIND_FUNCTION:
    case KIND_TYPEDEF:
    case KIND_COMPOUND_LITERAL:
    case KIND_INIT_LIST:
    case KIND_TYPE_TRAIT:
    case KIND_EXPLICIT_CAST:
        return true;
    default:
        return false;
    }
}

static void judge_types(struct contract_scan *contract, const struct node *node)
{
    if (!is_typed(node)) {
        return;
    }
    const struct node *child = node_first_child(node);
    bool measured = node->kind == KIND_TYPE_TRAIT && node->argument_type.length == 0 && child != NULL;
    struct text none = {"", 0};
    struct text types[] = {node->type, node->desugared_type, node->argument_type, node->argument_desugared,
                           measured ? child->type : none, measured ? child->desugared_type : none};
    struct contract_type_verdict verdict = first_verdict(&contract->names, types, sizeof types / sizeof types[0]);
    if (verdict.use != CONTRACT_TYPE_FINE) {
        add_use(contract, node, verdict.use == CONTRACT_TYPE_OFF_LIST ? "type" : not_pointer_kind(node), verdict.name);
    }
}

static bool is_handle_node(const struct contract_scan *contract, const struct node *node)
{
    return contract_type_is_handle_pointer(&contract->names, node->type) ||
           contract_type_is_handle_pointer(&contract->names, node->desugared_type);
}

static void judge_arithmetic(struct contract_scan *contract, const struct node *node)
{
    bool operator = node->kind == KIND_BINARY || node->kind == KIND_COMPOUND_ASSIGN || node->kind == KIND_UNARY;
    bool moves = operator && node_operator_is(node, moving_operators, sizeof moving_operators / sizeof moving_operators[0]);
    if (!moves && node->kind != KIND_SUBSCRIPT) {
        return;
    }
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node_has_content(node->inner[i]) && is_handle_node(contract, node->inner[i])) {
            add_use(contract, node, "arithmetic", node->inner[i]->type);
            return;
        }
    }
}

static void judge_cast(struct contract_scan *contract, const struct node *node)
{
    bool casting = node->kind == KIND_EXPLICIT_CAST || node->kind == KIND_IMPLICIT_CAST;
    bool converts = node->cast == CAST_BITS || node->cast == CAST_INTEGER_TO_POINTER;
    if (casting && converts && !is_null_constant(node_first_child(node)) && is_handle_node(contract, node)) {
        add_use(contract, node, "cast", node->type);
    }
}

static void judge(struct contract_scan *contract, const struct node *node)
{
    if (!file_in(contract, node, &contract->own_files)) {
        return;
    }
    judge_reference(contract, node);
    judge_member(contract, node);
    judge_types(contract, node);
    judge_arithmetic(contract, node);
    judge_cast(contract, node);
}

static void walk(struct contract_scan *contract, contract_visit *visit)
{
    struct arena *arena = contract->found.arena;
    struct list stack = {NULL, 0, 0};
    *(struct node **)list_add(arena, &stack, sizeof(struct node *)) = contract->scan->ast.root;
    while (stack.count > 0) {
        struct node *const *nodes = stack.items;
        struct node *node = nodes[--stack.count];
        if (!node_has_content(node)) {
            continue;
        }
        visit(contract, node);
        for (size_t i = node->inner_count; i > 0; i--) {
            *(struct node **)list_add(arena, &stack, sizeof(struct node *)) = node->inner[i - 1];
        }
    }
}

static struct text_set set_of(struct arena *arena, const struct list *texts)
{
    struct text_set set;
    text_set_build(arena, texts->items, texts->count, &set);
    return set;
}

static struct text_set shown_set(struct unit_files *files, const struct list *paths)
{
    struct list shown = {NULL, 0, 0};
    for (size_t i = 0; i < paths->count; i++) {
        list_add_text(files->work.arena, &shown, unit_files_show(files, unit_files_find(files, list_text(paths, i))));
    }
    return set_of(files->work.arena, &shown);
}

bool contract_uses_put(struct unit_scan *scan, const struct contract_request *request, struct json_value *facts)
{
    struct arena *arena = scan->work.arena;
    struct contract_scan *contract = arena_allocate(arena, sizeof *contract);
    memset(contract, 0, sizeof *contract);
    contract->scan = scan;
    contract->found.arena = arena;
    contract->contract_files = set_of(arena, request->contract);
    contract->own_files = shown_set(scan->files, request->own);
    walk(contract, learn);
    contract->names.typedefs = set_of(arena, &contract->typedefs);
    contract->names.tags = set_of(arena, &contract->tags);
    walk(contract, judge);
    json_put_literal(arena, facts, "contract_uses", fact_rows_unique_json(&contract->found));
    return !scan->work.failure->raised;
}
