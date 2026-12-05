#include "type_expand.h"

#include <string.h>

enum { EXPANSION_LIMIT = 200 };

static const struct type_tokens unknown_tokens = {NULL, 0, false};

struct type_tokens tokens_join(struct arena *arena, const struct type_tokens *parts, size_t count)
{
    struct type_tokens out = {NULL, 0, true};
    size_t total = 0;
    for (size_t i = 0; i < count; i++) {
        total += parts[i].count;
    }
    out.items = arena_allocate(arena, total * sizeof *out.items);
    for (size_t i = 0; i < count; i++) {
        if (parts[i].count > 0) {
            memcpy(out.items + out.count, parts[i].items, parts[i].count * sizeof *out.items);
        }
        out.count += parts[i].count;
    }
    return out;
}

struct type_tokens tokens_part(const struct type_tokens *tokens, size_t start, size_t end)
{
    struct type_tokens slice = {tokens->items + start, end - start, true};
    return slice;
}

static size_t next_typedef(const struct typedef_rules *rules, const struct type_tokens *tokens)
{
    const unsigned *words = rules->vocabulary->words;
    for (size_t i = 0; i < tokens->count; i++) {
        unsigned previous = i == 0 ? NAME_NONE : tokens->items[i - 1];
        bool tag = previous == words[WORD_STRUCT] || previous == words[WORD_UNION] || previous == words[WORD_ENUM];
        if (!tag && id_map_has(rules->typedefs, tokens->items[i]) && !is_type_word(rules->vocabulary, tokens->items[i])) {
            return i;
        }
    }
    return tokens->count;
}

struct expansion {
    struct type_tokens before;
    struct type_tokens under;
    struct type_tokens stars;
    struct type_tokens after;
};

static struct type_tokens expand_function_type(const struct type_vocabulary *vocabulary, struct arena *arena,
                                               const struct expansion *expansion, size_t open)
{
    const struct type_tokens *under = &expansion->under;
    unsigned opening = vocabulary->marks[MARK_OPEN_PARENTHESIS];
    unsigned closing = vocabulary->marks[MARK_CLOSE_PARENTHESIS];
    struct type_tokens parts[] = {expansion->before,
                                  tokens_part(under, 0, open),
                                  {&opening, 1, true},
                                  expansion->stars,
                                  {&closing, 1, true},
                                  tokens_part(under, open, under->count),
                                  expansion->after};
    return tokens_join(arena, parts, sizeof parts / sizeof parts[0]);
}

static struct type_tokens expand_function(const struct typedef_rules *rules, struct arena *arena, const struct expansion *expansion)
{
    const struct type_vocabulary *vocabulary = rules->vocabulary;
    const struct type_tokens *under = &expansion->under;
    size_t open = find_mark(vocabulary, under, MARK_OPEN_PARENTHESIS);
    bool starred = open + 1 < under->count && is_mark(vocabulary, under->items[open + 1], MARK_STAR);
    if (starred && open + 2 < under->count && is_mark(vocabulary, under->items[open + 2], MARK_CLOSE_PARENTHESIS)) {
        struct type_tokens parts[] = {expansion->before, tokens_part(under, 0, open + 2), expansion->stars,
                                      tokens_part(under, open + 2, under->count), expansion->after};
        return tokens_join(arena, parts, sizeof parts / sizeof parts[0]);
    }
    bool pointed = expansion->stars.count > 0 && !starred;
    if (pointed && open + 1 == under->count) {
        work_fail_literal(rules->work, "IndexError", "list index out of range");
    }
    return pointed ? expand_function_type(vocabulary, arena, expansion, open) : unknown_tokens;
}

static struct expansion *open_expansion(const struct typedef_rules *rules, struct arena *arena, const struct type_tokens *tokens, size_t place)
{
    unsigned written = *id_map_value(rules->typedefs, tokens->items[place]);
    struct expansion *expansion = arena_allocate(arena, sizeof *expansion);
    size_t end = place + 1;
    while (end < tokens->count && is_mark(rules->vocabulary, tokens->items[end], MARK_STAR)) {
        end++;
    }
    struct text under = type_without_attributes(arena, names_spelling(rules->vocabulary->names, written));
    expansion->before = tokens_part(tokens, 0, place);
    expansion->under = type_split(rules->vocabulary, arena, under);
    expansion->under.known = written != NAME_NONE;
    expansion->stars = tokens_part(tokens, place + 1, end);
    expansion->after = tokens_part(tokens, end, tokens->count);
    return expansion;
}

static struct type_tokens expand(const struct typedef_rules *rules, struct arena *arena, const struct type_tokens *tokens, size_t place)
{
    const struct type_vocabulary *vocabulary = rules->vocabulary;
    const struct expansion *expansion = open_expansion(rules, arena, tokens, place);
    const struct type_tokens *under = &expansion->under;
    if (!under->known || find_mark(vocabulary, under, MARK_OPEN_BRACKET) < under->count) {
        return unknown_tokens;
    }
    if (find_mark(vocabulary, under, MARK_OPEN_PARENTHESIS) < under->count) {
        return expand_function(rules, arena, expansion);
    }
    struct type_tokens parts[] = {expansion->before, *under, expansion->stars, expansion->after};
    return tokens_join(arena, parts, sizeof parts / sizeof parts[0]);
}

struct type_tokens type_expand(const struct typedef_rules *rules, struct arena *arena, struct text type)
{
    struct text plain = type_without_unnamed(arena, type_without_attributes(arena, type));
    struct type_tokens tokens = type_split(rules->vocabulary, arena, plain);
    for (size_t i = 0; i < EXPANSION_LIMIT; i++) {
        size_t place = next_typedef(rules, &tokens);
        if (place == tokens.count) {
            return tokens;
        }
        tokens = expand(rules, arena, &tokens, place);
        if (!tokens.known) {
            return tokens;
        }
    }
    return unknown_tokens;
}
