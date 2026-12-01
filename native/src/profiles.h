#ifndef RIGOR_PROFILES_H
#define RIGOR_PROFILES_H

#include "structure_data.h"
#include "third_party.h"

enum { PROFILE_COUNT = 7, TECHNIQUE_COUNT = 17 };

struct floor_reason {
    const char *profile;
    const char *rule;
    struct text detail;
};

struct floor_reasons {
    struct floor_reason *items;
    size_t count;
};

struct floor_input {
    const struct facts *facts;
    const struct structure *structure;
    const struct third_party *third;
};

extern const char *const profile_names[PROFILE_COUNT];

bool profile_is_known(struct text name);
void profiles_floor(struct arena *arena, const struct floor_input *input, struct floor_reasons *reasons);
size_t profiles_techniques(const struct text *profiles, size_t count, const char **techniques);
bool profiles_byte_buffer(struct arena *arena, struct text canonical);

#endif
