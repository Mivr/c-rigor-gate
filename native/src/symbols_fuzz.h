#ifndef RIGOR_SYMBOLS_FUZZ_H
#define RIGOR_SYMBOLS_FUZZ_H

#include "text.h"

#include <stdbool.h>

bool symbols_fuzz_target(struct text kind);
bool symbols_fuzz_entry(struct text symbol);
bool symbols_fuzz_denied(struct text symbol);
bool symbols_fuzz_hook(struct text symbol);
bool symbols_fuzz_allowed(struct text symbol);

#endif
