#ifndef RIGOR_REGEX_H
#define RIGOR_REGEX_H

#include "arena.h"
#include "text.h"

struct regex_node;
struct regex_first;

struct regex {
    const struct regex_node *root;
    size_t group_count;
    const char *const *group_names;
    const struct regex_first *first;
};

struct regex_found {
    struct text input;
    size_t start;
    size_t end;
    size_t *starts;
    size_t *ends;
};

bool regex_compile(struct arena *arena, const char *pattern, struct regex *regex);
bool regex_fullmatch(const struct regex *regex, struct text input);
bool regex_match(const struct regex *regex, struct text input);
bool regex_matches(struct arena *arena, const char *pattern, struct text input);
bool regex_search(struct arena *arena, const struct regex *regex, struct text input, struct regex_found *found);
void regex_pass_empty_match(struct regex_found *found);
bool regex_group(const struct regex *regex, const struct regex_found *found, const char *name, struct text *value);

#endif
