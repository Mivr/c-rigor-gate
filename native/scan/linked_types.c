#include "linked_types.h"

#include "buffer.h"
#include "pytext.h"

#include <string.h>

enum { TYPEDEF_DEPTH = 64 };

struct typedef_entry {
    struct list spellings;
    const struct ctype *type;
    bool resolved;
};

static bool is_word_byte(char byte)
{
    bool letter = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
    return letter || (byte >= '0' && byte <= '9') || byte == '_';
}

static bool is_blank(char byte)
{
    return byte == ' ' || byte == '\n' || byte == '\t' || byte == '\r';
}

static size_t digits_before(struct text type, size_t end)
{
    size_t start = end;
    while (start > 0 && type.bytes[start - 1] >= '0' && type.bytes[start - 1] <= '9') {
        start--;
    }
    return start < end && start > 0 && type.bytes[start - 1] == ':' ? start - 1 : end;
}

static size_t place_end(struct text type, size_t start)
{
    for (size_t close = start; close < type.length; close++) {
        size_t column = type.bytes[close] == ')' ? digits_before(type, close) : close;
        if (column < close && digits_before(type, column) < column) {
            return close + 1;
        }
    }
    return type.length;
}

static size_t balanced_end(struct text type, size_t open)
{
    long depth = 0;
    for (size_t place = open; place < type.length; place++) {
        depth += type.bytes[place] == '(' ? 1 : 0;
        depth -= type.bytes[place] == ')' ? 1 : 0;
        if (depth == 0) {
            return place + 1;
        }
    }
    return type.length;
}

static size_t attribute_end(struct text type, size_t start)
{
    size_t open = start + strlen("__attribute__");
    while (open < type.length && is_blank(type.bytes[open])) {
        open++;
    }
    return open < type.length && type.bytes[open] == '(' ? balanced_end(type, open) : open;
}

static size_t token_end(struct text type, size_t start)
{
    struct text rest = text_from(type, start);
    if (text_starts_with(rest, text_of("(unnamed ")) || text_starts_with(rest, text_of("(anonymous "))) {
        return place_end(type, start);
    }
    if (text_starts_with(rest, text_of("__attribute__"))) {
        return attribute_end(type, start);
    }
    if (text_starts_with(rest, text_of("..."))) {
        return start + 3;
    }
    size_t end = start + 1;
    while (is_word_byte(type.bytes[start]) && end < type.length && is_word_byte(type.bytes[end])) {
        end++;
    }
    return end;
}

static struct text without_blanks(struct arena *arena, struct text token)
{
    if (!text_starts_with(token, text_of("__attribute__"))) {
        return token;
    }
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < token.length; i++) {
        if (!is_blank(token.bytes[i])) {
            buffer_add_byte(&out, token.bytes[i]);
        }
    }
    return buffer_text(&out);
}

struct list linked_type_split(struct arena *arena, struct text type)
{
    struct list tokens = {NULL, 0, 0};
    size_t start = 0;
    while (start < type.length) {
        if (is_blank(type.bytes[start])) {
            start++;
            continue;
        }
        size_t end = token_end(type, start);
        list_add_text(arena, &tokens, without_blanks(arena, text_slice(type, start, end)));
        start = end;
    }
    return tokens;
}

static void add_spelling(struct linked_types *types, const struct node *node)
{
    struct arena *arena = types->arena;
    unsigned key = names_add(&types->names, node->name);
    if (id_map_add(arena, &types->index, key, (unsigned)types->entries.count)) {
        struct typedef_entry *fresh = list_add(arena, &types->entries, sizeof *fresh);
        memset(fresh, 0, sizeof *fresh);
    }
    struct typedef_entry *entries = types->entries.items;
    list_add_text(arena, &entries[*id_map_value(&types->index, key)].spellings, node->type);
}

void linked_types_open(struct linked_types *types, struct arena *arena, const struct node *root)
{
    struct list stack = {NULL, 0, 0};
    memset(types, 0, sizeof *types);
    types->arena = arena;
    names_open(&types->names, arena);
    *(const struct node **)list_add(arena, &stack, sizeof root) = root;
    while (stack.count > 0) {
        const struct node *const *items = stack.items;
        const struct node *node = items[--stack.count];
        if (node->kind == KIND_TYPEDEF && node->name.length > 0 && node->type.bytes != NULL) {
            add_spelling(types, node);
        }
        for (size_t i = 0; i < node->inner_count; i++) {
            if (node->inner[i] != NULL) {
                *(const struct node **)list_add(arena, &stack, sizeof root) = node->inner[i];
            }
        }
    }
}

static const struct ctype *agreed(struct linked_types *types, const struct list *spellings)
{
    const struct ctype *first = NULL;
    struct text printed = text_of("");
    for (size_t i = 0; i < spellings->count; i++) {
        const struct ctype *type = linked_type_read(types, list_text(spellings, i));
        struct text again = type != NULL ? ctype_print(types->arena, type) : text_of("");
        if (type == NULL || (first != NULL && !text_equal(printed, again))) {
            return NULL;
        }
        first = first != NULL ? first : type;
        printed = again;
    }
    return first;
}

const struct ctype *linked_typedef(struct linked_types *types, struct text name)
{
    unsigned key = names_find(&types->names, name);
    unsigned *index = key != NAME_NONE ? id_map_value(&types->index, key) : NULL;
    if (index == NULL || types->depth >= TYPEDEF_DEPTH) {
        return NULL;
    }
    struct typedef_entry *entry = &((struct typedef_entry *)types->entries.items)[*index];
    if (!entry->resolved) {
        entry->resolved = true;
        types->depth++;
        entry->type = agreed(types, &entry->spellings);
        types->depth--;
    }
    return entry->type;
}

struct text linked_type_text(struct linked_types *types, struct text type)
{
    const struct ctype *read = type.length > 0 ? linked_type_read(types, type) : NULL;
    struct text printed = read != NULL ? ctype_print(types->arena, read) : text_of("");
    return text_contains(printed, "[?]") ? text_of("") : printed;
}
