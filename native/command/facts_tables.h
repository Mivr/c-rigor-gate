#ifndef RIGOR_FACTS_TABLES_H
#define RIGOR_FACTS_TABLES_H

#include "command.h"
#include "facts.h"
#include "policy_tables.h"
#include "structure_data.h"
#include "third_party.h"
#include "work.h"

struct facts_paths {
    const char *policy;
    const char *facts;
    const char *structure;
};

struct facts_tables {
    struct json_value *document;
    struct policy_tables tables;
    struct facts_set facts;
    struct structure_set structures;
    struct third_party third;
};

bool facts_tables_load(struct command *command, struct facts_paths paths, struct facts_tables *tables);
bool facts_tables_check(struct command *command, struct facts_tables *tables);

#endif
