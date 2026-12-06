#ifndef RIGOR_STRUCTURE_DECIDE_H
#define RIGOR_STRUCTURE_DECIDE_H

#include "structure_judge.h"
#include "structure_model.h"
#include "text_set.h"

void structure_platform_findings(struct structure_model *model);
void structure_fact_findings(struct structure_model *model, const struct structure_policy *policy);
void structure_name_findings(struct structure_model *model);
void structure_integer_findings(struct structure_model *model);
void structure_link_findings(struct structure_model *model);
struct structure_linking;
size_t structure_graded_index(const struct structure_model *model, struct text label);
const struct structure_linking *structure_linking_build(const struct structure_model *model);
bool structure_linked(const struct structure_linking *linking, size_t left, size_t right);
bool structure_decide(struct structure_model *model, const struct structure_set *set, const struct structure_policy *policy);

#endif
