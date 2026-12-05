#include "accounting.h"

#include "ast.h"
#include "pyrepr.h"
#include "pytext.h"
#include "text_set.h"

struct audit {
    struct work work;
    const struct list *system_roots;
    struct text file;
    struct definitions found;
};

bool roots_hold(const struct list *roots, struct text file)
{
    for (size_t i = 0; i < roots->count; i++) {
        struct text root = list_text(roots, i);
        if (text_starts_with(file, root) && (file.length == root.length || file.bytes[root.length] == '/')) {
            return true;
        }
    }
    return false;
}

static bool is_definition(const struct json_value *value)
{
    const struct json_value *implicit = ast_member(value, "isImplicit");
    const struct json_value *inner = ast_member(value, "inner");
    if (!json_is_string(ast_member(value, "kind"), "FunctionDecl") || (implicit != NULL && json_is_truthy(implicit))) {
        return false;
    }
    for (size_t i = 0; inner != NULL && inner->kind == JSON_ARRAY && i < inner->count; i++) {
        if (json_is_string(ast_member(inner->items[i], "kind"), "CompoundStmt")) {
            return true;
        }
    }
    return false;
}

static void walk(struct audit *audit, const struct json_value *value);

static void walk_member(struct audit *audit, const struct json_member *member)
{
    if (text_is(member->key, "file") && member->value->kind == JSON_STRING) {
        audit->file = member->value->string;
    } else if (!text_is(member->key, "includedFrom")) {
        walk(audit, member->value);
    }
}

static void note_definition(struct audit *audit, const struct json_value *value, struct text file)
{
    bool inside = roots_hold(audit->system_roots, file);
    struct text name = ast_text(audit->work, value, "name");
    list_add_text(audit->work.arena, inside ? &audit->found.inside : &audit->found.outside, name);
}

static void walk_members(struct audit *audit, const struct json_value *value)
{
    bool is_located = false;
    struct text located = {"", 0};
    for (size_t i = 0; i < value->count; i++) {
        const struct json_member *member = &value->members[i];
        walk_member(audit, member);
        if (text_is(member->key, "loc")) {
            located = audit->file;
            is_located = true;
        }
    }
    if (is_definition(value)) {
        note_definition(audit, value, is_located ? located : audit->file);
    }
}

static void walk(struct audit *audit, const struct json_value *value)
{
    for (size_t i = 0; value->kind == JSON_ARRAY && i < value->count; i++) {
        walk(audit, value->items[i]);
    }
    if (value->kind == JSON_OBJECT) {
        walk_members(audit, value);
    }
}

static bool same_names(const struct list *left, const struct list *right)
{
    text_sort(left->items, left->count);
    text_sort(right->items, right->count);
    bool same = left->count == right->count;
    for (size_t i = 0; same && i < left->count; i++) {
        same = text_equal(list_text(left, i), list_text(right, i));
    }
    return same;
}

static void add_names(struct buffer *message, const char *label, const struct list *names)
{
    struct json_value *array = json_new(message->arena, JSON_ARRAY);
    for (size_t i = 0; i < names->count; i++) {
        json_append(message->arena, array, json_string(message->arena, list_text(names, i)));
    }
    buffer_add_string(message, label);
    pyrepr_value(message, array);
}

bool accounting_refuse(struct work work, const struct buffer *message)
{
    return !work.failure->raised && work_fail(work, "AccountingError", message);
}

bool accounting_check(struct work work, const struct json_value *ast, const struct list *system_roots, struct definitions *claimed)
{
    struct audit audit = {.work = work, .system_roots = system_roots, .file = {"", 0}};
    walk(&audit, ast);
    bool outside = same_names(&claimed->outside, &audit.found.outside);
    bool inside = same_names(&claimed->inside, &audit.found.inside);
    if (outside && inside) {
        return !work.failure->raised;
    }
    struct buffer message;
    buffer_start(&message, work.arena);
    if (!outside) {
        add_names(&message, "definitions in the AST ", &audit.found.outside);
        add_names(&message, ", accounted for ", &claimed->outside);
    }
    if (!inside) {
        add_names(&message, outside ? "toolchain definitions in the AST " : "; toolchain definitions in the AST ", &audit.found.inside);
        add_names(&message, ", passed over ", &claimed->inside);
    }
    return accounting_refuse(work, &message);
}
