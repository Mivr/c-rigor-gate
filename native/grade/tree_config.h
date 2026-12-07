#ifndef RIGOR_TREE_CONFIG_H
#define RIGOR_TREE_CONFIG_H

#include "grading.h"

struct json_value *tree_config_worker_image(struct arena *arena, struct text gate_config);
bool tree_config_text(const struct grading *grading, struct text gate_config, struct text *text);
bool tree_config_is_cell_name(struct text cell);
bool tree_config_check_cell(const struct grading *grading, struct text cell);

#endif
