#include "contract_records.h"

#include "expressions.h"
#include "pytext.h"

#include <string.h>

struct work_record {
    struct text tag;
    struct list aliases;
    struct list fields;
    bool broken;
};

struct record_use {
    const struct contract_scan *contract;
    const struct work_record *work;
    const struct node *parent;
    size_t position;
};

static bool holds_handle(const struct contract_scan *contract, const struct node *field)
{
    bool held = contract_type_holding(&contract->names, field->type) == CONTRACT_HOLDS_HANDLE;
    return held || contract_type_holding(&contract->names, field->desugared_type) == CONTRACT_HOLDS_HANDLE;
}

static bool has_handle_field(const struct contract_scan *contract, const struct node *record)
{
    for (size_t i = 0; i < record->inner_count; i++) {
        if (node_has_content(record->inner[i]) && record->inner[i]->kind == KIND_FIELD && holds_handle(contract, record->inner[i])) {
            return true;
        }
    }
    return false;
}

static bool is_initialised_field(const struct node *field)
{
    return field->name.length > 0 || node_is(field, NODE_IMPLICIT);
}

static bool names_itself(const struct node *node)
{
    struct text prefix = text_of("struct ");
    struct text type = node->type;
    if (!text_starts_with(type, prefix)) {
        return false;
    }
    return text_equal((struct text){type.bytes + prefix.length, type.length - prefix.length}, node->name);
}

static void learn_unnamed(struct arena *arena, struct work_record *work, const struct node *parent, size_t next)
{
    for (size_t i = next; i < parent->inner_count && node_has_content(parent->inner[i]) && parent->inner[i]->kind == KIND_TYPEDEF; i++) {
        if (names_itself(parent->inner[i])) {
            list_add_text(arena, &work->aliases, parent->inner[i]->name);
        }
    }
}

static void add_record(struct contract_scan *contract, const struct node *record, const struct node *parent, size_t next)
{
    struct arena *arena = contract->found.arena;
    struct work_record *work = list_add(arena, &contract->records, sizeof *work);
    memset(work, 0, sizeof *work);
    work->tag = record->name;
    if (record->name.length == 0) {
        learn_unnamed(arena, work, parent, next);
    }
    work->broken = work->broken || (work->tag.length == 0 && work->aliases.count == 0);
    for (size_t i = 0; i < record->inner_count; i++) {
        const struct node *field = record->inner[i];
        if (node_has_content(field) && field->kind == KIND_FIELD && is_initialised_field(field)) {
            *(const struct node **)list_add(arena, &work->fields, sizeof(struct node *)) = field;
        }
    }
}

static void find_in(struct contract_scan *contract, const struct node *parent)
{
    for (size_t i = 0; i < parent->inner_count; i++) {
        const struct node *child = parent->inner[i];
        bool record = node_has_content(child) && child->kind == KIND_RECORD && node_is(child, NODE_STRUCT);
        if (record && has_handle_field(contract, child)) {
            add_record(contract, child, parent, i + 1);
        }
    }
}

static enum contract_shape shape_of(const struct work_record *work, struct text type)
{
    struct contract_record_names names = {work->tag, &work->aliases};
    return contract_type_shape(&names, type);
}

static enum contract_shape node_shape(const struct work_record *work, const struct node *node)
{
    enum contract_shape shape = shape_of(work, node->type);
    return shape != CONTRACT_SHAPE_NONE ? shape : shape_of(work, node->desugared_type);
}

static bool has_alias(const struct work_record *work, struct text name)
{
    for (size_t i = 0; i < work->aliases.count; i++) {
        if (text_equal(list_text(&work->aliases, i), name)) {
            return true;
        }
    }
    return false;
}

static void learn_alias(struct contract_scan *contract, const struct node *node)
{
    struct work_record *works = contract->records.items;
    for (size_t i = 0; node->kind == KIND_TYPEDEF && i < contract->records.count; i++) {
        if (node_shape(&works[i], node) == CONTRACT_SHAPE_EXACT && !has_alias(&works[i], node->name)) {
            list_add_text(contract->found.arena, &works[i].aliases, node->name);
        }
    }
}

static bool breaks_declaration(const struct contract_scan *contract, const struct work_record *work, const struct node *node)
{
    enum contract_shape shape = node_shape(work, node);
    bool lasting = node_is(node, NODE_STATIC) || node_is(node, NODE_EXTERN) || id_map_has(&contract->file_scope, node->identity);
    if (shape == CONTRACT_SHAPE_NONE) {
        return false;
    }
    if (node->kind == KIND_VARIABLE) {
        return shape != CONTRACT_SHAPE_EXACT || lasting;
    }
    if (node->kind == KIND_PARAMETER) {
        return shape != CONTRACT_SHAPE_POINTER && shape != CONTRACT_SHAPE_EXACT;
    }
    return node->kind != KIND_TYPEDEF || shape != CONTRACT_SHAPE_EXACT;
}

static bool returns_record(const struct work_record *work, const struct node *node)
{
    struct text type = node->type;
    size_t open = text_find(type, text_of("("), 0);
    return shape_of(work, (struct text){type.bytes, open < type.length ? open : type.length}) != CONTRACT_SHAPE_NONE;
}

static bool is_handle_source(const struct contract_scan *contract, const struct node *node)
{
    const struct node *source = peel_casts((struct node *)(uintptr_t)node);
    if (is_null_constant(node) || source->kind == KIND_IMPLICIT_VALUE) {
        return true;
    }
    const struct node *target = source->referenced;
    bool named = source->kind == KIND_DECLARATION_REFERENCE && target != NULL;
    bool held = named && (target->kind == KIND_PARAMETER || target->kind == KIND_VARIABLE);
    return held && contract_handle_of(contract, target).length > 0;
}

static bool writes_handle_field(const struct contract_scan *contract, const struct work_record *work, const struct node *left)
{
    const struct node *target = peel_casts((struct node *)(uintptr_t)left);
    const struct node *const *fields = work->fields.items;
    for (size_t i = 0; target->kind == KIND_MEMBER && i < work->fields.count; i++) {
        if (fields[i]->identity == target->member && holds_handle(contract, fields[i])) {
            return true;
        }
    }
    return false;
}

static bool breaks_assignment(const struct contract_scan *contract, const struct work_record *work, const struct node *node)
{
    static const char *const assign[] = {"="};
    if (node->kind != KIND_BINARY || !node_operator_is(node, assign, 1) || node->inner_count < 2) {
        return false;
    }
    if (!node_has_content(node->inner[0]) || !node_has_content(node->inner[1])) {
        return false;
    }
    return writes_handle_field(contract, work, node->inner[0]) && !is_handle_source(contract, node->inner[1]);
}

static bool breaks_init(const struct contract_scan *contract, const struct work_record *work, const struct node *node)
{
    const struct node *const *fields = work->fields.items;
    if (node->kind != KIND_INIT_LIST || node_shape(work, node) != CONTRACT_SHAPE_EXACT) {
        return false;
    }
    for (size_t i = 0; i < node->inner_count && i < work->fields.count; i++) {
        if (holds_handle(contract, fields[i]) && !is_handle_source(contract, node->inner[i])) {
            return true;
        }
    }
    return false;
}

static bool breaks_conversion(const struct work_record *work, const struct node *node)
{
    bool cast = node->kind == KIND_IMPLICIT_CAST || node->kind == KIND_EXPLICIT_CAST;
    const struct node *operand = node_first_child(node);
    if (!cast || operand == NULL || node->cast == CAST_FUNCTION_TO_POINTER) {
        return false;
    }
    enum contract_shape into = node_shape(work, node);
    return into != CONTRACT_SHAPE_NONE && into != node_shape(work, operand);
}

static bool is_record_member(const struct work_record *work, const struct node *node)
{
    const struct node *base = node->kind == KIND_MEMBER ? node_first_child(node) : NULL;
    enum contract_shape shape = base == NULL ? CONTRACT_SHAPE_NONE : node_shape(work, base);
    return shape == CONTRACT_SHAPE_EXACT || shape == CONTRACT_SHAPE_POINTER;
}

static bool is_operator(const struct node *node, const char *operator)
{
    return node->kind == KIND_UNARY && text_is(node->operator, operator);
}

static const struct node *unparenthesised(const struct node *node)
{
    while (node->kind == KIND_PARENTHESES && node_only_child(node) != NULL) {
        node = node_only_child(node);
    }
    return node;
}

static bool leaks_member(const struct work_record *work, const struct node *parent, const struct node *child)
{
    if (!is_record_member(work, unparenthesised(child))) {
        return false;
    }
    bool decayed = parent->kind == KIND_IMPLICIT_CAST && parent->cast == CAST_ARRAY_TO_POINTER;
    return decayed || is_operator(parent, "&");
}

static bool is_function_name(const struct node *node)
{
    bool named = node->kind == KIND_DECLARATION_REFERENCE && node->referenced != NULL;
    return (named && node->referenced->kind == KIND_FUNCTION) || node->cast == CAST_FUNCTION_TO_POINTER;
}

static const struct node *function_of(const struct contract_scan *contract, const struct node *call)
{
    const struct node *callee = call->inner_count > 0 ? peel_casts(call->inner[0]) : NULL;
    const struct node *stub = callee != NULL && callee->kind == KIND_DECLARATION_REFERENCE ? callee->referenced : NULL;
    const unsigned *row = stub == NULL ? NULL : id_map_value(&contract->function_rows, stub->identity);
    return row == NULL ? NULL : ((const struct node *const *)contract->functions.items)[*row];
}

static const struct node *callee_parameter(const struct contract_scan *contract, const struct node *call, size_t position)
{
    const struct node *function = function_of(contract, call);
    if (function == NULL || position == 0) {
        return NULL;
    }
    size_t seen = 0;
    for (size_t i = 0; i < function->inner_count; i++) {
        const struct node *parameter = function->inner[i];
        if (node_has_content(parameter) && parameter->kind == KIND_PARAMETER && ++seen == position) {
            return parameter;
        }
    }
    return NULL;
}

static bool is_named_object(const struct node *node)
{
    const struct node *target = peel_casts((struct node *)(uintptr_t)node);
    bool named = target->kind == KIND_DECLARATION_REFERENCE && target->referenced != NULL;
    return named && (target->referenced->kind == KIND_VARIABLE || target->referenced->kind == KIND_PARAMETER);
}

static bool passes_argument(const struct record_use *use, enum contract_shape shape)
{
    const struct node *parameter = callee_parameter(use->contract, use->parent, use->position);
    return parameter != NULL && node_shape(use->work, parameter) == shape;
}

static bool keeps_cast(const struct record_use *use, enum contract_shape shape)
{
    const struct node *parent = use->parent;
    bool cast = parent->kind == KIND_IMPLICIT_CAST || parent->kind == KIND_EXPLICIT_CAST;
    return cast && (parent->cast == CAST_TO_VOID || node_shape(use->work, parent) == shape);
}

static bool allows_exact(const struct record_use *use, const struct node *child)
{
    const struct node *parent = use->parent;
    if (parent->kind == KIND_MEMBER || keeps_cast(use, CONTRACT_SHAPE_EXACT)) {
        return true;
    }
    if (is_operator(parent, "&")) {
        return is_named_object(child);
    }
    if (parent->kind == KIND_VARIABLE) {
        return child->kind == KIND_INIT_LIST;
    }
    return parent->kind == KIND_CALL && passes_argument(use, CONTRACT_SHAPE_EXACT);
}

static bool allows_pointer(const struct record_use *use)
{
    const struct node *parent = use->parent;
    if (parent->kind == KIND_MEMBER || is_operator(parent, "*") || keeps_cast(use, CONTRACT_SHAPE_POINTER)) {
        return true;
    }
    return parent->kind == KIND_CALL && passes_argument(use, CONTRACT_SHAPE_POINTER);
}

static bool breaks_use(const struct record_use *use, const struct node *child)
{
    if (!node_is(child, NODE_EXPRESSION) || child->kind == KIND_COMPOUND_LITERAL || is_function_name(child)) {
        return false;
    }
    if (leaks_member(use->work, use->parent, child)) {
        return true;
    }
    enum contract_shape shape = node_shape(use->work, child);
    if (shape == CONTRACT_SHAPE_NONE || use->parent->kind == KIND_PARENTHESES) {
        return false;
    }
    if (shape == CONTRACT_SHAPE_EXACT) {
        return !allows_exact(use, child);
    }
    return shape != CONTRACT_SHAPE_POINTER || !allows_pointer(use);
}

static bool breaks_children(const struct contract_scan *contract, const struct work_record *work, const struct node *node)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        struct record_use use = {contract, work, node, i};
        if (node_has_content(node->inner[i]) && breaks_use(&use, node->inner[i])) {
            return true;
        }
    }
    return false;
}

static bool is_declaration(const struct node *node)
{
    switch (node->kind) {
    case KIND_VARIABLE:
    case KIND_PARAMETER:
    case KIND_TYPEDEF:
    case KIND_FIELD:
    case KIND_COMPOUND_LITERAL:
        return true;
    default:
        return false;
    }
}

static bool breaks_record(const struct contract_scan *contract, const struct work_record *work, const struct node *node)
{
    if (is_declaration(node) && breaks_declaration(contract, work, node)) {
        return true;
    }
    if (node->kind == KIND_FUNCTION && returns_record(work, node)) {
        return true;
    }
    bool writes = breaks_assignment(contract, work, node) || breaks_init(contract, work, node);
    return writes || breaks_conversion(work, node) || breaks_children(contract, work, node);
}

static void judge_records(struct contract_scan *contract, const struct node *node)
{
    struct work_record *works = contract->records.items;
    for (size_t i = 0; i < contract->records.count; i++) {
        works[i].broken = works[i].broken || breaks_record(contract, &works[i], node);
    }
}

static void learn_function(struct contract_scan *contract, const struct node *node)
{
    if (node->kind != KIND_FUNCTION || node->identity == NAME_NONE) {
        return;
    }
    id_map_add(contract->found.arena, &contract->function_rows, node->identity, (unsigned)contract->functions.count);
    *(const struct node **)list_add(contract->found.arena, &contract->functions, sizeof(struct node *)) = node;
}

void contract_records_find(struct contract_scan *contract)
{
    contract_walk(contract, learn_function);
    contract_walk(contract, find_in);
    contract_walk(contract, learn_alias);
    contract_walk(contract, judge_records);
}

bool contract_records_allow(const struct contract_scan *contract, const struct node *field)
{
    const struct work_record *works = contract->records.items;
    for (size_t i = 0; i < contract->records.count; i++) {
        const struct node *const *fields = works[i].fields.items;
        for (size_t j = 0; !works[i].broken && j < works[i].fields.count; j++) {
            if (fields[j] == field) {
                return true;
            }
        }
    }
    return false;
}
