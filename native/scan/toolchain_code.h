#ifndef RIGOR_SCAN_TOOLCHAIN_CODE_H
#define RIGOR_SCAN_TOOLCHAIN_CODE_H

#include "declaration.h"
#include "fact_list.h"
#include "id_map.h"
#include "tokens.h"

struct toolchain_code {
    struct names *names;
    long depth;
    struct list head;
    struct owner opened;
    struct id_map body;
    struct list pending;
    struct id_map body_index;
    struct list bodies;
    bool lost;
    struct list direct;
};

void toolchain_code_feed(struct toolchain_code *code, struct token token, struct place place);
void toolchain_code_leave(struct toolchain_code *code);
void toolchain_code_settle(struct toolchain_code *code);
const struct id_map *toolchain_code_reach(const struct toolchain_code *code, unsigned name);

#endif
