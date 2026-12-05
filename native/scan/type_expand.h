#ifndef RIGOR_SCAN_TYPE_EXPAND_H
#define RIGOR_SCAN_TYPE_EXPAND_H

#include "id_map.h"
#include "type_tokens.h"

struct typedef_rules {
    struct work work;
    const struct type_vocabulary *vocabulary;
    const struct id_map *typedefs;
};

struct type_tokens tokens_join(struct arena *arena, const struct type_tokens *parts, size_t count);
struct type_tokens tokens_part(const struct type_tokens *tokens, size_t start, size_t end);
struct type_tokens type_expand(const struct typedef_rules *rules, struct arena *arena, struct text type);

#endif
