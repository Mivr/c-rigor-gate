#ifndef RIGOR_SCAN_FACT_LIST_H
#define RIGOR_SCAN_FACT_LIST_H

#include "json.h"
#include "work.h"

struct place {
    struct text file;
    long long line;
};

struct fact {
    struct text name;
    struct place place;
    bool gate;
};

enum fact_order { FACTS_BY_NAME, FACTS_BY_PLACE };

void fact_add(struct arena *arena, struct list *facts, struct text name, struct place place);
void facts_sort(struct list *facts, enum fact_order order);
struct json_value *facts_json(struct arena *arena, const struct list *facts, const char *name_key);

#endif
