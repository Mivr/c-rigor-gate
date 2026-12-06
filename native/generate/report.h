#ifndef RIGOR_REPORT_H
#define RIGOR_REPORT_H

#include "failure.h"
#include "buffer.h"

enum tool_exit { TOOL_DONE = 0, TOOL_FAILED = 1, TOOL_USAGE = 2, TOOL_FARM = 75 };

bool report_as_refusal(struct failure *failure);
bool report_refuse(struct failure *failure, const struct buffer *message);
int report_failure(struct arena *arena, const char *program, const struct failure *failure);

#endif
