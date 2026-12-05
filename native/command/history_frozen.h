#ifndef RIGOR_HISTORY_FROZEN_H
#define RIGOR_HISTORY_FROZEN_H

#include "decoupling_config.h"
#include "gitfacts.h"
#include "history_layout.h"
#include "work.h"

struct history_frozen {
    const struct git *git;
    const struct decoupling_config *config;
    struct json_value *listing;
};

bool history_frozen_list(struct history_frozen *frozen, struct text commit, const struct history_layout *layout);
void history_frozen_want(const struct history_frozen *frozen, struct list *wanted);
bool history_frozen_read(const struct history_frozen *frozen, struct gitfacts_blobs *blobs, struct json_value **model);

#endif
