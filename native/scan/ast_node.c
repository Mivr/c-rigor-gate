#include "ast_node.h"

#include "ast_spots.h"
#include "pyrepr.h"
#include "pytext.h"

#include <string.h>

static bool read_text(struct work work, const struct json_value *value, const char *field, struct text *text)
{
    if (value->kind == JSON_NULL) {
        return true;
    }
    if (value->kind != JSON_STRING) {
        return fail_shape(work, field);
    }
    *text = value->string;
    return true;
}

static unsigned ends_with(struct text spelling, const char *ending, unsigned flags)
{
    return text_ends_with(spelling, text_of(ending)) ? flags : 0;
}

static void read_type(struct work work, const struct json_value *value, struct text *type, struct text *desugared)
{
    if (value->kind != JSON_OBJECT) {
        fail_shape(work, "type");
        return;
    }
    const struct json_value *written = last_member(value, "qualType");
    const struct json_value *plain = last_member(value, "desugaredQualType");
    if (written != NULL) {
        read_text(work, written, "qualType", type);
    }
    if (plain != NULL) {
        read_text(work, plain, "desugaredQualType", desugared);
    }
}

static void read_value(struct work work, struct node *node, const struct json_value *value)
{
    if (value->kind == JSON_STRING) {
        node->value = value->string;
        node->flags |= NODE_TEXT_VALUE;
    } else if (value->kind == JSON_INTEGER) {
        struct buffer digits;
        buffer_start(&digits, work.arena);
        buffer_add_signed(&digits, value->integer);
        node->value = value->digits.length > 0 ? value->digits : buffer_text(&digits);
    }
}

struct text_field {
    const char *key;
    size_t offset;
};

static const struct text_field text_fields[] = {
    {"name", offsetof(struct node, name)},
    {"mangledName", offsetof(struct node, linked_name)},
    {"opcode", offsetof(struct node, operator)},
};

struct flag_field {
    const char *key;
    unsigned flag;
};

static const struct flag_field flag_fields[] = {
    {"completeDefinition", NODE_COMPLETE},
    {"hasElse", NODE_HAS_ELSE},
    {"isImplicit", NODE_IMPLICIT},
};

static bool read_plain_member(struct work work, struct node *node, const struct json_member *member)
{
    for (size_t i = 0; i < sizeof text_fields / sizeof text_fields[0]; i++) {
        if (text_is(member->key, text_fields[i].key)) {
            unsigned char *bytes = (unsigned char *)node;
            read_text(work, member->value, text_fields[i].key, (struct text *)(void *)(bytes + text_fields[i].offset));
            return true;
        }
    }
    for (size_t i = 0; i < sizeof flag_fields / sizeof flag_fields[0]; i++) {
        if (text_is(member->key, flag_fields[i].key)) {
            node->flags |= json_is_truthy(member->value) ? flag_fields[i].flag : 0;
            return true;
        }
    }
    return false;
}

static void set_kind(struct node *node, struct text word)
{
    node->kind = node_kind_of(word);
    node->flags |= ends_with(word, "Expr", NODE_EXPRESSION | NODE_EXPRESSION_NAME) | ends_with(word, "Operator", NODE_EXPRESSION) |
                   ends_with(word, "Literal", NODE_EXPRESSION);
}

static void set_storage(struct node *node, struct text word)
{
    node->flags |= text_is(word, "static") ? NODE_STATIC : text_is(word, "extern") ? NODE_EXTERN : 0;
}

static void set_tag(struct node *node, struct text word)
{
    node->tag = word;
    node->flags |= text_is(word, "struct") ? NODE_STRUCT : text_is(word, "union") ? NODE_UNION : 0;
}

static void set_cast(struct node *node, struct text word)
{
    node->cast = cast_kind_of(word);
}

struct word_field {
    const char *key;
    void (*set)(struct node *node, struct text word);
};

static const struct word_field word_fields[] = {
    {"kind", set_kind},
    {"storageClass", set_storage},
    {"tagUsed", set_tag},
    {"castKind", set_cast},
};

static void read_word_member(struct work work, struct node *node, const struct json_member *member)
{
    for (size_t i = 0; i < sizeof word_fields / sizeof word_fields[0]; i++) {
        struct text word = {NULL, 0};
        if (text_is(member->key, word_fields[i].key) && read_text(work, member->value, word_fields[i].key, &word) && word.bytes != NULL) {
            word_fields[i].set(node, word);
        }
    }
    if (text_is(member->key, "init")) {
        node->flags |= NODE_HAS_INITIALIZER;
    }
    if (text_is(member->key, "aliasee") && member->value->kind == JSON_STRING) {
        node->linked_name = member->value->string;
        node->flags |= NODE_HAS_ALIAS;
    }
}

static struct node *new_node(struct ast *ast)
{
    struct node *node = arena_allocate(ast->files->work.arena, sizeof *node);
    memset(node, 0, sizeof *node);
    return node;
}

static unsigned read_identity(struct ast *ast, const struct json_value *value, const char *field)
{
    struct text identity = text_of("");
    read_text(ast->files->work, value, field, &identity);
    return identity.length == 0 ? NAME_NONE : names_add(ast->files->names, identity);
}

static void read_members(struct ast *ast, struct node *node, const struct json_value *object);

static struct node *read_stub(struct ast *ast, const struct json_value *value)
{
    if (value->kind != JSON_OBJECT) {
        return NULL;
    }
    struct node *node = new_node(ast);
    read_members(ast, node, value);
    return node;
}

static bool read_link_member(struct ast *ast, struct node *node, const struct json_member *member)
{
    if (text_is(member->key, "id")) {
        node->identity = read_identity(ast, member->value, "id");
    } else if (text_is(member->key, "previousDecl")) {
        node->previous = read_identity(ast, member->value, "previousDecl");
    } else if (text_is(member->key, "referencedDecl")) {
        node->referenced = read_stub(ast, member->value);
    } else if (text_is(member->key, "cleanup_function")) {
        node->cleanup = read_stub(ast, member->value);
    } else {
        return false;
    }
    return true;
}

static void read_members(struct ast *ast, struct node *node, const struct json_value *object)
{
    struct work work = ast->files->work;
    for (size_t i = 0; i < object->count; i++) {
        const struct json_member *member = &object->members[i];
        if (text_is(member->key, "type")) {
            read_type(work, member->value, &node->type, &node->desugared_type);
        } else if (text_is(member->key, "argType")) {
            read_type(work, member->value, &node->argument_type, &node->argument_desugared);
        } else if (text_is(member->key, "value")) {
            read_value(work, node, member->value);
        } else if (!read_link_member(ast, node, member) && !read_plain_member(work, node, member)) {
            read_word_member(work, node, member);
        }
    }
}

static void read_spots(struct ast *ast, struct node *node, const struct json_value *object)
{
    const struct json_value *location = last_member(object, "loc");
    const struct json_value *range = last_member(object, "range");
    node->location = spot_read(ast, location);
    if (range == NULL) {
        return;
    }
    if (range->kind != JSON_OBJECT) {
        fail_shape(ast->files->work, "range");
        return;
    }
    node->begin = spot_read(ast, last_member(range, "begin"));
    node->end = spot_read(ast, last_member(range, "end"));
}

static const char *const structured_keys[] = {
    "access", "adjustedTypeArg", "aliasedNamespace", "anyInit", "args", "argType", "attrs", "baseInit", "bases", "begin", "callReturnType",
    "categoryDecl", "classType", "cleanup_function", "cleanups", "computeLHSType", "computeResultType", "conversionFunc", "ctorType", "decl",
    "defaultArg", "definitionData", "delegatingInit", "dtor", "encodedType", "end", "exceptionTypes", "expansionLoc", "explicitTemplateArgs",
    "extendingDecl", "field", "fixedUnderlyingType", "foundReferencedDecl", "fpoptions", "fromDecl", "getter", "implementation", "includedFrom",
    "inherited from", "interface", "ivarDecl", "loc", "lookups", "nominatedNamespace", "operatorDeleteDecl", "operatorNewDecl",
    "originalNamespace", "ownedTagDecl", "path", "positions", "previous", "property", "propertyDecl", "protocol", "protocols", "range",
    "referencedDecl", "returnType", "setter", "spellingLoc", "super", "superType", "target", "templateArgsAsWritten", "type", "typeArg",
    "typeAsWritten", "typeSourceInfo", "var"};

static bool is_child_list(struct text key)
{
    return text_is(key, "inner") || text_is(key, "array_filler");
}

static bool is_known_structure(struct text key)
{
    for (size_t i = 0; i < sizeof structured_keys / sizeof structured_keys[0]; i++) {
        if (text_is(key, structured_keys[i])) {
            return true;
        }
    }
    return false;
}

static bool refuse_key(struct work work, struct text key)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "the dump has a node with an unknown key that holds values: ");
    pyrepr_text(&message, key);
    return work_fail(work, "TypeError", &message);
}

static bool count_member(struct work work, const struct json_member *member, size_t *children)
{
    enum json_kind kind = member->value->kind;
    if (!is_child_list(member->key)) {
        return (kind != JSON_OBJECT && kind != JSON_ARRAY) || is_known_structure(member->key) || refuse_key(work, member->key);
    }
    if (kind != JSON_ARRAY) {
        return fail_shape(work, "inner");
    }
    *children += member->value->count;
    return true;
}

static struct node *read_node(struct ast *ast, const struct json_value *object);

static void read_children(struct ast *ast, struct node *node, const struct json_value *object)
{
    size_t children = 0;
    for (size_t i = 0; i < object->count; i++) {
        if (!count_member(ast->files->work, &object->members[i], &children)) {
            return;
        }
    }
    if (children == 0) {
        return;
    }
    node->inner = arena_allocate(ast->files->work.arena, children * sizeof(struct node *));
    for (size_t i = 0; i < object->count; i++) {
        const struct json_member *member = &object->members[i];
        for (size_t j = 0; is_child_list(member->key) && j < member->value->count; j++) {
            node->inner[node->inner_count++] = read_node(ast, member->value->items[j]);
        }
    }
}

static struct node *read_node(struct ast *ast, const struct json_value *object)
{
    if (object->kind != JSON_OBJECT || ast->files->work.failure->raised) {
        return NULL;
    }
    struct node *node = new_node(ast);
    node->flags = object->count == 0 ? NODE_EMPTY : 0;
    read_members(ast, node, object);
    read_spots(ast, node, object);
    read_children(ast, node, object);
    return node;
}

bool ast_read(struct ast *ast, const struct json_value *document)
{
    ast->current = unit_files_find(ast->files, text_of(""));
    if (document->kind != JSON_OBJECT) {
        return fail_shape(ast->files->work, "the root");
    }
    ast->root = read_node(ast, document);
    return !ast->files->work.failure->raised;
}

bool node_is(const struct node *node, unsigned flag)
{
    return (node->flags & flag) != 0;
}

bool node_has_content(const struct node *node)
{
    return node != NULL && !node_is(node, NODE_EMPTY);
}

size_t node_child_count(const struct node *node)
{
    size_t count = 0;
    for (size_t i = 0; i < node->inner_count; i++) {
        count += node->inner[i] != NULL ? 1 : 0;
    }
    return count;
}

struct node *node_first_child(const struct node *node)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node->inner[i] != NULL) {
            return node->inner[i];
        }
    }
    return NULL;
}

struct node *node_only_child(const struct node *node)
{
    return node_child_count(node) == 1 ? node_first_child(node) : NULL;
}

struct node *node_body(const struct node *node)
{
    for (size_t i = 0; i < node->inner_count; i++) {
        if (node->inner[i] != NULL && node->inner[i]->kind == KIND_COMPOUND) {
            return node->inner[i];
        }
    }
    return NULL;
}

struct text node_type(const struct node *node)
{
    return node->desugared_type.length > 0 ? node->desugared_type : node->type;
}

bool node_operator_is(const struct node *node, const char *const *operators, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (text_is(node->operator, operators[i])) {
            return true;
        }
    }
    return false;
}
