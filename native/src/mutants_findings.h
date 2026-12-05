#ifndef RIGOR_MUTANTS_FINDINGS_H
#define RIGOR_MUTANTS_FINDINGS_H

#include "mutants_verdict.h"
#include "text_set.h"

struct product_place {
    const struct json_value *cell;
    struct text_set packages;
};

void module_blindness(struct module_run *run);
void module_skipped(struct module_run *run, const struct product_place *product);
void module_hidden(struct module_run *run);
void module_function_kinds(struct module_run *run);
struct json_value *module_summary(struct module_run *run, struct json_value *perf);

#endif
