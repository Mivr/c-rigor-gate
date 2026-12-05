#ifndef RIGOR_CATALOG_CHAIN_H
#define RIGOR_CATALOG_CHAIN_H

#include "buffer.h"

struct text catalog_chain_start(struct arena *arena, struct text scope);
struct text catalog_chain_next(struct arena *arena, struct text previous, struct text entry_hash);
bool catalog_is_digest(struct text hex);

#endif
