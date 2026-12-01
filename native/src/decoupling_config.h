#ifndef RIGOR_DECOUPLING_CONFIG_H
#define RIGOR_DECOUPLING_CONFIG_H

#include "failure.h"
#include "text_list.h"
#include "text_set.h"

enum decoupling_key {
    DECOUPLING_CONTRACT,
    DECOUPLING_COMPONENT,
    DECOUPLING_COMPOSITION,
    DECOUPLING_FAKE,
    DECOUPLING_FROZEN,
    DECOUPLING_INTEGRATION,
    DECOUPLING_SIMULATION,
    DECOUPLING_MAY_USE,
    DECOUPLING_KEY_COUNT
};

struct decoupling_config {
    bool declared;
    struct text_list patterns[DECOUPLING_KEY_COUNT];
    struct text_set allow;
};

struct decoupling_files {
    const char *config;
    const char *architecture;
    size_t extra_frames;
};

struct decoupling_product {
    const char *product_toml;
    size_t extra_frames;
};

bool decoupling_config_load(struct arena *arena, const struct decoupling_files *files, struct decoupling_config *config,
                            struct failure *failure);
bool decoupling_config_for_product(struct arena *arena, struct decoupling_product product, struct decoupling_config *config,
                                   struct failure *failure);
bool decoupling_is_in(const struct decoupling_config *config, enum decoupling_key key, struct text label);
bool decoupling_freezes(const struct decoupling_config *config);

#endif
