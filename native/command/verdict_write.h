#ifndef RIGOR_VERDICT_WRITE_H
#define RIGOR_VERDICT_WRITE_H

#include "command.h"
#include "verdict.h"

struct verdict_place {
    const char *order_file;
    const char *results;
    const char *out;
    struct text *written;
};

bool verdict_write(struct command *command, const struct verdict_place *place, const struct gate_documents *documents, struct json_value *core);
bool verdict_print(struct command *command, const struct json_value *core, const char *after);

#endif
