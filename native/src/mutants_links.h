#ifndef RIGOR_MUTANTS_LINKS_H
#define RIGOR_MUTANTS_LINKS_H

#include "buffer.h"
#include "judge.h"
#include "mutants_plan.h"
#include "pyset.h"

struct link_graph {
    struct judge_context *context;
    const struct layout *layout;
    const struct json_value *links;
    struct json_value *names;
    struct buffer nodes;
    struct buffer stack;
    struct buffer wanted;
    struct buffer unresolved;
    struct buffer visits;
    struct buffer finished;
    size_t module;
    struct pyset external;
    unsigned generation;
};

struct link_roots {
    struct text module;
    struct text_list tests;
    struct text_list binaries;
};

void mutants_links_start(struct judge_context *context, const struct layout *layout, struct link_graph *graph);
struct text_list mutants_links_order(const struct link_graph *graph);
bool mutants_links_unresolved(struct link_graph *graph, const struct link_roots *roots, struct json_value **unresolved);

#endif
