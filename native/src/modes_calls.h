#ifndef RIGOR_MODES_CALLS_H
#define RIGOR_MODES_CALLS_H

#include "modes_dir.h"

struct modes_calls {
    struct mode_unit *units;
    struct mode_unit **by_name;
    bool *used;
    size_t count;
};

bool modes_calls_load(const struct facts_reader *reader, struct text label, struct modes_calls *calls);
struct mode_unit *modes_calls_find(const struct modes_calls *calls, struct text name);

#endif
