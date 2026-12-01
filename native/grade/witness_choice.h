#ifndef RIGOR_WITNESS_CHOICE_H
#define RIGOR_WITNESS_CHOICE_H

#include "grade.h"

bool witness_choice_open(struct grade *grade);
bool witness_choice_make(struct grade *grade);
bool witness_choice_modules(struct grade *grade, struct planned_modules *modules);
const char *witness_choice_head(const struct grade *grade);
struct json_value *witness_choice_plan(const struct grade *grade);

#endif
