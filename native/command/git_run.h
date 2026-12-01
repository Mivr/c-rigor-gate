#ifndef RIGOR_GIT_RUN_H
#define RIGOR_GIT_RUN_H

#include "child.h"

struct git {
    struct arena *arena;
    struct failure *failure;
    const char *repository;
};

struct git_words {
    const struct text *items;
    size_t count;
};

extern const char *const git_environment[];

bool git_call(const struct git *git, struct git_words words, const struct text *input, struct child_result *result);
bool git_output(const struct git *git, struct git_words words, struct text *output);
bool git_yes_no(const struct git *git, struct git_words words, bool *answer);
bool git_resolve_commit(const struct git *git, const char *revision, struct text *commit);
bool git_merge_base(const struct git *git, struct text base, struct text head, struct text *commit);
bool git_commit_exists(const struct git *git, struct text commit, bool *exists);
bool git_is_ancestor(const struct git *git, struct text ancestor, struct text head, bool *answer);
bool git_is_commit_id(struct text value);

#endif
