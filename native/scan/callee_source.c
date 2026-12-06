#include "callee_source.h"

#include "expressions.h"
#include "pytext.h"

static void note_lasting(struct unit_scan *scan, const struct node *node, bool file_scope)
{
    bool lasting = (file_scope || node_is(node, NODE_STATIC)) && !node_is(node, NODE_EXTERN) && !node_is(node, NODE_THREAD);
    if (node->kind == KIND_VARIABLE && node->identity != NAME_NONE && lasting) {
        id_map_add(scan->work.arena, &scan->lasting, node->identity, 0);
    }
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node->inner[i] != NULL) {
            note_lasting(scan, node->inner[i], false);
        }
    }
}

static bool reads_inner(const struct node *node, bool read)
{
    if (node->kind == KIND_PARENTHESES) {
        return read;
    }
    return node->kind == KIND_IMPLICIT_CAST && node->cast == CAST_LVALUE_TO_RVALUE;
}

static void note_written(struct unit_scan *scan, const struct node *node, bool read)
{
    const struct node *declaration = node->kind == KIND_DECLARATION_REFERENCE ? node->referenced : NULL;
    if (declaration != NULL && declaration->kind == KIND_PARAMETER && !read) {
        id_map_add(scan->work.arena, &scan->written, declaration->identity, 0);
    }
    bool inner_read = reads_inner(node, read);
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node->inner[i] != NULL) {
            note_written(scan, node->inner[i], inner_read);
        }
    }
}

void lasting_open(struct unit_scan *scan)
{
    const struct node *root = scan->ast.root;
    for (size_t i = 0; root != NULL && i < root->inner_count; i++) {
        if (root->inner[i] != NULL) {
            note_lasting(scan, root->inner[i], true);
        }
    }
    if (root != NULL) {
        note_written(scan, root, false);
    }
}

struct cursor {
    struct text type;
    size_t offset;
    bool is_const;
};

static char peek(const struct cursor *cursor)
{
    return cursor->offset < cursor->type.length ? cursor->type.bytes[cursor->offset] : '\0';
}

static bool take_qualifier(struct cursor *cursor)
{
    static const char *const words[] = {"const", "volatile", "restrict"};
    struct text rest = text_from(cursor->type, cursor->offset);
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        if (text_starts_with(rest, text_of(words[i]))) {
            cursor->offset += text_of(words[i]).length;
            cursor->is_const = cursor->is_const || i == 0;
            return true;
        }
    }
    return false;
}

static bool read_stars(struct cursor *cursor)
{
    bool starred = false;
    for (;;) {
        char next = peek(cursor);
        if (next == '*') {
            starred = true;
            cursor->is_const = false;
        } else if (next != ' ' && !take_qualifier(cursor)) {
            return starred;
        }
        cursor->offset += next == '*' || next == ' ' ? 1 : 0;
    }
}

static bool skip_bounds(struct cursor *cursor)
{
    while (peek(cursor) == '[') {
        cursor->offset = text_find(cursor->type, text_of("]"), cursor->offset);
        if (cursor->offset == cursor->type.length) {
            return false;
        }
        cursor->offset++;
    }
    return true;
}

static bool declarator_const(struct text type)
{
    struct cursor cursor = {type, text_find(type, text_of("("), 0), false};
    while (peek(&cursor) == '(') {
        cursor.offset++;
        if (!read_stars(&cursor)) {
            return false;
        }
    }
    return skip_bounds(&cursor) && peek(&cursor) == ')' && cursor.is_const;
}

static bool object_const(struct text type)
{
    size_t star = type.length;
    for (size_t i = 0; i < type.length; i++) {
        star = type.bytes[i] == '*' ? i : star;
    }
    if (star == type.length) {
        return text_starts_with(type, text_of("const "));
    }
    struct cursor cursor = {type, star, false};
    return read_stars(&cursor) && skip_bounds(&cursor) && cursor.offset == type.length && cursor.is_const;
}

static size_t last_close(struct text type)
{
    size_t close = type.length;
    for (size_t i = 0; i < type.length; i++) {
        close = type.bytes[i] == ')' ? i : close;
    }
    return close;
}

static bool unnamed_record_const(struct text type, size_t open)
{
    struct text rest = text_from(type, open);
    bool unnamed = text_starts_with(rest, text_of("(unnamed ")) || text_starts_with(rest, text_of("(anonymous "));
    if (!unnamed || text_find(type, text_of("("), open + 1) != type.length || last_close(type) == type.length) {
        return false;
    }
    struct cursor cursor = {type, last_close(type) + 1, false};
    return skip_bounds(&cursor) && cursor.offset == type.length && text_starts_with(type, text_of("const "));
}

static bool const_at_top(struct text type)
{
    size_t open = text_find(type, text_of("("), 0);
    if (open == type.length) {
        return object_const(type);
    }
    return declarator_const(type) || unnamed_record_const(type, open);
}

static bool is_const(const struct node *node)
{
    return const_at_top(node->type) || const_at_top(node->desugared_type);
}

static struct text drop_word(struct text type, const char *word)
{
    return text_starts_with(type, text_of(word)) ? text_from(type, text_of(word).length) : type;
}

static bool is_union(const struct node *node)
{
    struct text type = node->desugared_type.length > 0 ? node->desugared_type : node->type;
    type = drop_word(drop_word(type, "const "), "volatile ");
    return text_starts_with(type, text_of("union "));
}

static bool is_constant_variable(const struct unit_scan *scan, const struct node *reference)
{
    const struct node *variable = reference->referenced;
    bool lasting = variable != NULL && variable->kind == KIND_VARIABLE && id_map_has(&scan->lasting, variable->identity);
    return lasting && is_const(reference);
}

static bool has_constant_root(const struct unit_scan *scan, struct node *node)
{
    node = peel_casts(node);
    struct node *base = node_first_child(node);
    if (node->kind == KIND_DECLARATION_REFERENCE) {
        return is_constant_variable(scan, node);
    }
    if (base == NULL) {
        return false;
    }
    if (node->kind == KIND_MEMBER && !node_is(node, NODE_ARROW)) {
        return has_constant_root(scan, base);
    }
    bool decayed = base->kind == KIND_IMPLICIT_CAST && base->cast == CAST_ARRAY_TO_POINTER;
    return node->kind == KIND_SUBSCRIPT && decayed && has_constant_root(scan, base);
}

static struct text record_tag(const struct node *pointer)
{
    struct text type = pointer->desugared_type.length > 0 ? pointer->desugared_type : pointer->type;
    const char *const words[] = {"const ", "volatile ", "struct ", "union "};
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        type = drop_word(type, words[i]);
    }
    size_t space = text_find(type, text_of(" "), 0);
    size_t star = text_find(type, text_of("*"), 0);
    return text_slice(type, 0, space < star ? space : star);
}

static struct json_value *source_kind(struct unit_scan *scan, const char *kind)
{
    struct json_value *source = json_new(scan->work.arena, JSON_OBJECT);
    json_put_literal(scan->work.arena, source, "kind", json_literal(scan->work.arena, kind));
    return source;
}

static struct json_value *port_source(struct unit_scan *scan, const struct node *member)
{
    const struct node *pointer = node_first_child(member);
    if (pointer == NULL || !is_const(member)) {
        return source_kind(scan, "mutable");
    }
    struct json_value *source = source_kind(scan, "port");
    json_put_literal(scan->work.arena, source, "tag", json_string(scan->work.arena, record_tag(pointer)));
    json_put_literal(scan->work.arena, source, "field", json_string(scan->work.arena, member->name));
    return source;
}

static struct json_value *reference_source(struct unit_scan *scan, struct node *reference)
{
    const struct node *declaration = reference->referenced;
    bool parameter = declaration != NULL && declaration->kind == KIND_PARAMETER;
    if (parameter && !id_map_has(&scan->written, declaration->identity)) {
        struct json_value *source = source_kind(scan, "parameter");
        json_put_literal(scan->work.arena, source, "name", json_string(scan->work.arena, declaration->name));
        return source;
    }
    return source_kind(scan, has_constant_root(scan, reference) ? "const-table" : "mutable");
}

static bool has_union_step(struct node *node)
{
    node = peel_casts(node);
    struct node *base = node_first_child(node);
    if (base == NULL || (node->kind != KIND_MEMBER && node->kind != KIND_SUBSCRIPT)) {
        return false;
    }
    return (node->kind == KIND_MEMBER && is_union(base)) || has_union_step(base);
}

static bool is_function_type(const struct node *node)
{
    struct text type = node->desugared_type.length > 0 ? node->desugared_type : node->type;
    return text_contains(type, "(") && !text_contains(type, "(*");
}

static bool is_plain_step(const struct node *node)
{
    static const char *const operators[] = {"*"};
    if (node->kind == KIND_PARENTHESES) {
        return true;
    }
    if (node->kind == KIND_IMPLICIT_CAST) {
        return node->cast == CAST_LVALUE_TO_RVALUE || node->cast == CAST_FUNCTION_TO_POINTER;
    }
    return node->kind == KIND_UNARY && node_operator_is(node, operators, 1) && is_function_type(node);
}

static struct node *callee_peel(struct node *callee)
{
    while (is_plain_step(callee) && node_only_child(callee) != NULL) {
        callee = node_only_child(callee);
    }
    return callee;
}

static bool reaches_arrow(const struct node *node)
{
    while (node != NULL && (node->kind == KIND_PARENTHESES || (node->kind == KIND_MEMBER && !node_is(node, NODE_ARROW)))) {
        node = node_first_child(node);
    }
    return node != NULL && node->kind == KIND_MEMBER;
}

static struct json_value *member_source(struct unit_scan *scan, struct node *source)
{
    if (has_union_step(source)) {
        return source_kind(scan, "other");
    }
    if (source->kind == KIND_MEMBER && reaches_arrow(node_first_child(source))) {
        return port_source(scan, source);
    }
    return source_kind(scan, is_const(source) && has_constant_root(scan, source) ? "const-table" : "mutable");
}

struct json_value *callee_source(struct unit_scan *scan, struct node *callee)
{
    struct node *source = callee_peel(callee);
    if (source->kind == KIND_DECLARATION_REFERENCE) {
        return reference_source(scan, source);
    }
    if (source->kind == KIND_MEMBER && node_is(source, NODE_ARROW)) {
        return port_source(scan, source);
    }
    if (source->kind == KIND_MEMBER || source->kind == KIND_SUBSCRIPT) {
        return member_source(scan, source);
    }
    return source_kind(scan, "other");
}
