#ifndef RIGOR_GATE_CHECKOUT_H
#define RIGOR_GATE_CHECKOUT_H

#include "grading.h"

bool gate_checkout_find(struct grading *grading);
bool gate_checkout_check_copies(struct grading *grading);

#endif
