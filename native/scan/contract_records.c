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

static const char *const moving_operators[] = {"+", "-", "+=", "-=", "++", "--"};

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

static void add_record(struct contract_scan *contract, const struct node *record, const struct node *next)
{
    struct arena *arena = contract->found.arena;
    struct work_record *work = list_add(arena, &contract->records, sizeof *work);
    memset(work, 0, sizeof *work);
    work->tag = record->name;
    if (record->name.length == 0 && next != NULL && node_has_content(next) && next->kind == KIND_TYPEDEF) {
        list_add_text(arena, &work->aliases, next->name);
    }
    work->broken = work->tag.length == 0 && work->aliases.count == 0;
    for (size_t i = 0; i < record->inner_count; i++) {
        if (node_has_content(record->inner[i]) && record->inner[i]->kind == KIND_FIELD) {
            *(const struct node **)list_add(arena, &work->fields, sizeof(struct node *)) = record->inner[i];
        }
    }
}

static void find_in(struct contract_scan *contract, const struct node *parent)
{
    for (size_t i = 0; i < parent->inner_count; i++) {
        const struct node *child = parent->inner[i];
        bool record = node_has_content(child) && child->kind == KIND_RECORD && node_is(child, NODE_STRUCT);
        if (record && has_handle_field(contract, child)) {
            add_record(contract, child, i + 1 < parent->inner_count ? parent->inner[i + 1] : NULL);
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
        return shape != CONTRACT_SHAPE_POINTER;
    }
    return node->kind != KIND_TYPEDEF || shape != CONTRACT_SHAPE_EXACT;
}

static bool returns_record(const struct work_record *work, const struct node *node)
{
    struct text type = node->type;
    size_t open = text_find(type, text_of("("), 0);
    return shape_of(work, (struct text){type.bytes, open < type.length ? open : type.length}) != CONTRACT_SHAPE_NONE;
}

static bool breaks_cast(const struct contract_scan *contract, const struct work_record *work, const struct node *node)
{
    const struct node *operand = node_first_child(node);
    enum contract_shape into = node_shape(work, node);
    enum contract_shape from = operand == NULL ? CONTRACT_SHAPE_NONE : node_shape(work, operand);
    bool harmless = node->cast == CAST_FUNCTION_TO_POINTER || node->cast == CAST_TO_VOID;
    if ((into == CONTRACT_SHAPE_NONE && from == CONTRACT_SHAPE_NONE) || harmless) {
        return false;
    }
    if (into == CONTRACT_SHAPE_EXACT && node->cast == CAST_LVALUE_TO_RVALUE) {
        return !id_map_has(&contract->voided, node->identity);
    }
    return into != from || into == CONTRACT_SHAPE_OTHER;
}

static bool is_local_object(const struct node *node)
{
    const struct node *target = peel_casts((struct node *)(uintptr_t)node);
    bool named = target->kind == KIND_DECLARATION_REFERENCE && target->referenced != NULL;
    return named && target->referenced->kind == KIND_VARIABLE;
}

static bool breaks_unary(const struct work_record *work, const struct node *node)
{
    static const char *const address[] = {"&"};
    static const char *const steps[] = {"++", "--"};
    const struct node *operand = node_first_child(node);
    if (operand == NULL) {
        return false;
    }
    if (node_operator_is(node, steps, sizeof steps / sizeof steps[0])) {
        return node_shape(work, operand) == CONTRACT_SHAPE_POINTER;
    }
    enum contract_shape shape = node_shape(work, node);
    if (!node_operator_is(node, address, 1) || shape == CONTRACT_SHAPE_NONE) {
        return false;
    }
    return shape != CONTRACT_SHAPE_POINTER || !is_local_object(operand);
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

static bool has_operands(const struct node *node)
{
    if (node->inner_count < 2 || node->inner[0] == NULL || node->inner[1] == NULL) {
        return false;
    }
    return node_has_content(node->inner[0]) && node_has_content(node->inner[1]);
}

static bool breaks_binary(const struct contract_scan *contract, const struct work_record *work, const struct node *node)
{
    static const char *const assign[] = {"="};
    if (!has_operands(node)) {
        return false;
    }
    const struct node *left = node->inner[0];
    const struct node *right = node->inner[1];
    if (node_operator_is(node, moving_operators, sizeof moving_operators / sizeof moving_operators[0])) {
        return node_shape(work, left) == CONTRACT_SHAPE_POINTER || node_shape(work, right) == CONTRACT_SHAPE_POINTER;
    }
    if (!node_operator_is(node, assign, 1)) {
        return false;
    }
    return writes_handle_field(contract, work, left) && !is_handle_source(contract, right);
}

static bool breaks_subscript(const struct work_record *work, const struct node *node)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node_has_content(node->inner[i]) && node_shape(work, node->inner[i]) == CONTRACT_SHAPE_POINTER) {
            return true;
        }
    }
    return false;
}

static bool breaks_init(const struct contract_scan *contract, const struct work_record *work, const struct node *node)
{
    const struct node *const *fields = work->fields.items;
    if (node_shape(work, node) != CONTRACT_SHAPE_EXACT) {
        return false;
    }
    for (size_t i = 0; i < node->inner_count && i < work->fields.count; i++) {
        if (holds_handle(contract, fields[i]) && !is_handle_source(contract, node->inner[i])) {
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

static bool breaks_expression(const struct contract_scan *contract, const struct work_record *work, const struct node *node)
{
    switch (node->kind) {
    case KIND_FUNCTION:
        return returns_record(work, node);
    case KIND_EXPLICIT_CAST:
    case KIND_IMPLICIT_CAST:
        return breaks_cast(contract, work, node);
    case KIND_UNARY:
        return breaks_unary(work, node);
    case KIND_BINARY:
    case KIND_COMPOUND_ASSIGN:
        return breaks_binary(contract, work, node);
    case KIND_SUBSCRIPT:
        return breaks_subscript(work, node);
    case KIND_INIT_LIST:
        return breaks_init(contract, work, node);
    default:
        return false;
    }
}

static void judge_records(struct contract_scan *contract, const struct node *node)
{
    struct work_record *works = contract->records.items;
    for (size_t i = 0; i < contract->records.count; i++) {
        bool broken = is_declaration(node) ? breaks_declaration(contract, &works[i], node) : breaks_expression(contract, &works[i], node);
        works[i].broken = works[i].broken || broken;
    }
}

static void learn_voided(struct contract_scan *contract, const struct node *node)
{
    const struct node *operand = node_first_child(node);
    if (node->cast == CAST_TO_VOID && operand != NULL) {
        id_map_add(contract->found.arena, &contract->voided, operand->identity, 1);
    }
}

void contract_records_find(struct contract_scan *contract)
{
    contract_walk(contract, learn_voided);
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
