#ifndef RIGOR_SYMBOLS_HOOKS_H
#define RIGOR_SYMBOLS_HOOKS_H

#include "symbols.h"

bool symbols_sanitizer_hook(struct text symbol);
void symbols_hook_findings(const struct symbols_target *target);

#endif
