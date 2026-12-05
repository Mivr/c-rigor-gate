#ifndef RIGOR_THIRD_PARTY_H
#define RIGOR_THIRD_PARTY_H

#include "facts.h"

struct judge_context;

struct third_party {
    struct text_set allowed;
    struct text_set test_allowed;
    struct text_set trusted;
    struct text_set prefixes;
    struct text_set lifetime_exports;
    struct text_set lifetime_types;
    struct text_set registration_calls;
};

struct list_file {
    const char *path;
    const char *pattern;
    const char *what;
    struct text_set *lines;
};

struct facts_list {
    const struct facts **items;
    size_t count;
};

struct facts_split {
    struct facts_list products;
    struct facts_list libraries;
    struct facts_list dropped;
};

bool third_party_load(struct arena *arena, const char *directory, struct third_party *third, struct failure *failure);
bool third_party_labels(struct arena *arena, const char *path, struct text_set *labels, struct failure *failure);
bool third_party_lines(struct arena *arena, struct failure *failure, const struct list_file *file, struct text_set *lines);
void third_party_split_quietly(struct arena *arena, const struct facts_set *facts, const struct third_party *third,
                               struct facts_split *split);
void third_party_split(struct judge_context *context, const struct facts_set *facts, const struct third_party *third,
                       struct facts_split *split);
const struct facts *facts_list_find(const struct facts_list *list, struct text label);

#endif
