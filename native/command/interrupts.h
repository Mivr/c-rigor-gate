#ifndef RIGOR_INTERRUPTS_H
#define RIGOR_INTERRUPTS_H

#include <stdbool.h>

void interrupts_catch(void);
bool interrupts_came(void);
bool interrupts_end(void);

#endif
