#include "escape_kinds.h"
#include "escape_scope.h"

struct value_walk {
    const struct escape_scope *scope;
    struct name_span texts;
    size_t index;
    unsigned previous;
    struct list openings;
    size_t open_calls;
    bool closed_group;
};

static enum escape_kind kind_of(const struct escape_scope *scope, unsigned name)
{
    const unsigned *kind = id_map_value(&scope->kinds, name);
    return kind == NULL ? ESCAPE_UNKNOWN : (enum escape_kind)*kind;
}

static unsigned name_ahead(const struct value_walk *walk, size_t distance)
{
    return walk->index + distance < walk->texts.count ? walk->texts.names[walk->index + distance] : NAME_NONE;
}

static bool takes_address(const struct value_walk *walk)
{
    enum escape_kind kind = kind_of(walk->scope, name_ahead(walk, 1));
    unsigned further = name_ahead(walk, 2);
    if (kind == ESCAPE_PLAIN || kind == ESCAPE_ARRAY) {
        return true;
    }
    bool pointer = kind == ESCAPE_POINTER || kind == ESCAPE_DERIVED_POINTER;
    return pointer && further != NAME_ARROW && further != NAME_OPEN_BRACKET && further != NAME_DOT;
}

static bool is_address(const struct value_walk *walk)
{
    const struct names *names = walk->scope->names;
    unsigned name = walk->texts.names[walk->index];
    bool before_value = names_is(names, walk->previous, NAME_BEFORE_VALUE);
    if (name == NAME_AMPERSAND && (before_value || walk->closed_group)) {
        return takes_address(walk);
    }
    enum escape_kind kind = kind_of(walk->scope, name);
    if (kind != ESCAPE_ARRAY && kind != ESCAPE_DERIVED_POINTER) {
        return false;
    }
    bool used_as_value = before_value && !names_is(names, walk->previous, NAME_NOT_BEFORE_ARRAY);
    return (used_as_value || walk->closed_group) && names_is(names, name_ahead(walk, 1), NAME_AFTER_VALUE);
}

static void skip_sizeof(struct value_walk *walk)
{
    size_t closing = walk->index;
    if (name_ahead(walk, 1) == NAME_OPEN_PARENTHESIS) {
        find_closing(walk->texts, walk->index + 1, &closing);
        walk->index = closing + 1;
    } else {
        walk->index += 2;
    }
    walk->previous = NAME_GUARD_CALL;
}

static void open_group(struct value_walk *walk, unsigned name)
{
    const struct names *names = walk->scope->names;
    bool after_operand = names_is_plain_identifier(names, walk->previous) || walk->previous == NAME_CLOSE_PARENTHESIS ||
                         walk->previous == NAME_CLOSE_BRACKET;
    bool *calls = list_add(names->arena, &walk->openings, sizeof *calls);
    *calls = name == NAME_OPEN_BRACKET || after_operand;
    walk->open_calls += *calls ? 1 : 0;
}

static void close_group(struct value_walk *walk)
{
    const bool *calls = walk->openings.items;
    walk->closed_group = false;
    if (walk->openings.count > 0) {
        bool call = calls[--walk->openings.count];
        walk->open_calls -= call ? 1 : 0;
        walk->closed_group = !call;
    }
}

static bool step(struct value_walk *walk)
{
    unsigned name = walk->texts.names[walk->index];
    if (name == NAME_CLOSE_PARENTHESIS || name == NAME_CLOSE_BRACKET) {
        close_group(walk);
    } else {
        if (name == NAME_OPEN_PARENTHESIS || name == NAME_OPEN_BRACKET) {
            open_group(walk, name);
        } else if (walk->open_calls == 0 && is_address(walk)) {
            return true;
        }
        walk->closed_group = false;
    }
    walk->previous = name;
    walk->index++;
    return false;
}

bool escape_scope_derives(const struct escape_scope *scope, struct name_span expression)
{
    struct value_walk walk = {.scope = scope, .texts = expression, .previous = NAME_NONE};
    while (walk.index < walk.texts.count) {
        if (walk.texts.names[walk.index] == NAME_SIZEOF) {
            skip_sizeof(&walk);
        } else if (step(&walk)) {
            return true;
        }
    }
    return false;
}
