#ifndef RIGOR_DECOUPLING_IFACE_H
#define RIGOR_DECOUPLING_IFACE_H

#include "decoupling_config.h"
#include "decoupling_model.h"

struct decoupling_modules {
    size_t *targets;
    size_t count;
};

struct decoupling_modules decoupling_frozen_modules(const struct decoupling_model *model, const struct decoupling_config *config);
bool decoupling_frozen_headers(struct decoupling_model *model, size_t target, struct text_set *headers);

#endif
