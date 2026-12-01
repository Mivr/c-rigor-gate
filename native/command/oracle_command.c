#include "oracle_command.h"

#include "gate_report.h"
#include "oracle_judge.h"

enum { BUNDLE, RESULTS, POLICY, NORMALISE, EXCLUDED, OUT, OPTIONS };

static const struct option_spec options[] = {{"--bundle", OPTION_VALUE, 1, false}, {"--results", OPTION_VALUE, 1, true},
                                             {"--policy", OPTION_VALUE, 1, false}, {"--normalise", OPTION_VALUE, 1, false},
                                             {"--excluded", OPTION_VALUE, 1, false}, {"--out", OPTION_VALUE, 1, false}};

static const struct option_parser parser = {"rigor oracle",
                                            "usage: rigor oracle [-h] [--bundle BUNDLE] --results RESULTS [--policy POLICY]\n"
                                            "                    [--normalise NORMALISE] [--excluded EXCLUDED] [--out OUT]\n",
                                            options, OPTIONS};

static bool run(struct command *command, int *exit_code)
{
    const struct oracle_inputs inputs = {command_option(command, POLICY),   command_option(command, BUNDLE),  command_option(command, NORMALISE),
                                         command_option(command, EXCLUDED), command_option(command, RESULTS), 0};
    gate_report_start(command, "oracle", command_option(command, OUT));
    return oracle_report(&command->context, &inputs) && gate_report_finish(command, exit_code);
}

const struct command_entry oracle_command = {"oracle", NULL, &parser, NULL, run};
