#include "fuzz_command.h"

#include "fuzz_judge.h"
#include "gate_report.h"

enum { RESULTS, POLICY, FACTS, APPLICABILITY, REGRESSIONS, PRODUCT_CELL, PRODUCT_ROOT, OUT, OPTIONS };

static const struct option_spec options[] = {{"--results", OPTION_VALUE, 1, true},       {"--policy", OPTION_VALUE, 1, true},
                                             {"--facts", OPTION_VALUE, 1, true},         {"--applicability", OPTION_VALUE, 1, false},
                                             {"--regressions", OPTION_VALUE, 1, false},  {"--product-cell", OPTION_VALUE, 1, false},
                                             {"--product-root", OPTION_VALUE, 1, false}, {"--out", OPTION_VALUE, 1, false}};

static const struct option_parser parser = {"rigor fuzz",
                                            "usage: rigor fuzz [-h] --results RESULTS --policy POLICY --facts FACTS\n"
                                            "                  [--applicability T.json] [--regressions REGRESSIONS]\n"
                                            "                  [--product-cell PRODUCT_CELL] [--product-root PRODUCT_ROOT]\n"
                                            "                  [--out OUT]\n",
                                            options, OPTIONS};

static const char *given_or(const struct command *command, size_t option, const char *other)
{
    const char *value = command_option(command, option);
    return value != NULL ? value : other;
}

static bool run(struct command *command, int *exit_code)
{
    const struct fuzz_inputs inputs = {command_option(command, POLICY),        command_option(command, FACTS),
                                       command_option(command, RESULTS),       command_option(command, APPLICABILITY),
                                       command_option(command, REGRESSIONS),   given_or(command, PRODUCT_CELL, "product"),
                                       given_or(command, PRODUCT_ROOT, "."),        NULL};
    gate_report_start(command, "fuzz", command_option(command, OUT));
    return fuzz_report(&command->context, &inputs) && gate_report_finish(command, exit_code);
}

const struct command_entry fuzz_command = {"fuzz", NULL, &parser, NULL, run};
