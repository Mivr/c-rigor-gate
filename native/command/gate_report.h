#ifndef RIGOR_GATE_REPORT_H
#define RIGOR_GATE_REPORT_H

#include "command.h"

void gate_report_start(struct command *command, const char *gate, const char *out);
bool gate_report_finish(struct command *command, int *exit_code);
bool gate_report_finish_below(struct command *command, struct text output, int *exit_code);

#endif
