#ifndef RIGOR_SIM_SETTINGS_H
#define RIGOR_SIM_SETTINGS_H

#include "grading.h"

enum { SIM_SETTING_CAPACITY = 4 };

struct sim_settings {
    struct text words[SIM_SETTING_CAPACITY];
    size_t count;
    struct json_value *soak;
    bool needs_facts;
    bool needs_table;
};

void sim_settings_read(const struct grading *grading, struct sim_settings *settings);

#endif
