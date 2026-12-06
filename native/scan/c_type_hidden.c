#include "c_types.h"

#include "pytext.h"

#include <ctype.h>

struct typeof_parts {
    struct text before;
    struct text argument;
    struct text after;
};

static void add_name(struct c_types *types, struct list *found, struct text type)
{
    if (type.length > 0) {
        unsigned *slot = list_add(types->work.arena, found, sizeof *slot);
        *slot = names_add(types->names, type);
    }
}

static size_t closing_of(struct text type, size_t open)
{
    size_t depth = 0;
    for (size_t i = open; i < type.length; i++) {
        depth += type.bytes[i] == '(' ? 1 : 0;
        depth -= type.bytes[i] == ')' ? 1 : 0;
        if (depth == 0) {
            return i;
        }
    }
    return type.length;
}

static bool split_typeof(struct text type, struct typeof_parts *parts)
{
    size_t start = text_find(type, text_of("typeof"), 0);
    size_t open = start;
    while (open < type.length && type.bytes[open] != '(') {
        open++;
    }
    size_t close = closing_of(type, open);
    if (start == type.length || close >= type.length) {
        return false;
    }
    while (start > 0 && type.bytes[start - 1] == '_') {
        start--;
    }
    parts->before = text_slice(type, 0, start);
    parts->argument = text_slice(type, open + 1, close);
    parts->after = text_from(type, close + 1);
    return true;
}

static struct text pointee(struct text type)
{
    return text_slice(type, 0, text_find(type, text_of("*"), 0));
}

static void add_variable(struct c_types *types, struct list *found, struct text name, bool deref)
{
    const unsigned *index = id_map_value(&types->variable_index, names_add(types->names, name));
    if (index == NULL) {
        return;
    }
    const struct list *variables = types->variables.items;
    const unsigned *items = variables[*index].items;
    for (size_t i = 0; i < variables[*index].count; i++) {
        struct text type = names_spelling(types->names, items[i]);
        add_name(types, found, deref ? pointee(type) : type);
    }
}

static size_t identifier_end(struct text argument, size_t start)
{
    size_t end = start;
    bool first = isalpha((unsigned char)argument.bytes[start]) || argument.bytes[start] == '_';
    while (first && end < argument.length && (isalnum((unsigned char)argument.bytes[end]) || argument.bytes[end] == '_')) {
        end++;
    }
    return end;
}

static void add_variables(struct c_types *types, struct list *found, struct text argument)
{
    bool deref = text_contains(argument, "*") || text_contains(argument, "->") || text_contains(argument, "[");
    size_t i = 0;
    while (i < argument.length) {
        size_t end = identifier_end(argument, i);
        if (end > i) {
            add_variable(types, found, text_slice(argument, i, end), deref);
        }
        i = end > i ? end : i + 1;
    }
}

struct text c_type_unnamed_place(struct text type)
{
    struct text none = {NULL, 0};
    size_t open = text_find(type, text_of("(unnamed "), 0);
    open = open < type.length ? open : text_find(type, text_of("(anonymous "), 0);
    size_t marker = text_find(type, text_of(" at "), open);
    size_t close = text_find(type, text_of(")"), marker);
    return close < type.length ? text_slice(type, marker + 4, close) : none;
}

struct list c_type_typedef_types(struct c_types *types, unsigned type)
{
    struct list found = {NULL, 0, 0};
    struct text spelled = names_spelling(types->names, type);
    bool direct = c_type_unnamed_place(spelled).length > 0 || text_contains(spelled, "*");
    size_t i = direct ? spelled.length : 0;
    while (i < spelled.length) {
        size_t end = identifier_end(spelled, i);
        const unsigned *written = end > i ? id_map_value(&types->typedefs, names_add(types->names, text_slice(spelled, i, end))) : NULL;
        if (written != NULL && *written != NAME_NONE) {
            unsigned *slot = list_add(types->work.arena, &found, sizeof *slot);
            *slot = *written;
        }
        i = end > i ? end : i + 1;
    }
    return found;
}

void c_type_note_variable(struct c_types *types, const struct node *node)
{
    struct arena *arena = types->work.arena;
    unsigned name = names_add(types->names, node->name);
    if (id_map_add(arena, &types->variable_index, name, (unsigned)types->variables.count)) {
        list_add(arena, &types->variables, sizeof(struct list));
    }
    struct list *variables = types->variables.items;
    struct list *found = &variables[*id_map_value(&types->variable_index, name)];
    add_name(types, found, node->type);
    add_name(types, found, node->desugared_type);
}

struct list c_type_typeof_types(struct c_types *types, unsigned type)
{
    struct list found = {NULL, 0, 0};
    struct typeof_parts parts;
    struct text spelled = names_spelling(types->names, type);
    if (!split_typeof(spelled, &parts) || text_contains(parts.after, "*") || text_contains(parts.argument, "&")) {
        return found;
    }
    struct arena *arena = types->work.arena;
    add_name(types, &found, text_concat(arena, text_concat(arena, parts.before, parts.argument), parts.after));
    add_variables(types, &found, parts.argument);
    return found;
}
