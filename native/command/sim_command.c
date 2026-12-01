#include "sim_command.h"

#include "gate_report.h"
#include "sim_judge.h"

enum { RESULTS, POLICY, FACTS, SALT, SALT_IDENT, SPEC, APPLICABILITY, REGRESSIONS, TIER, OUT, OPTIONS };

static const struct option_spec options[] = {{"--results", OPTION_VALUE, 1, true},        {"--policy", OPTION_VALUE, 1, true},
                                             {"--facts", OPTION_VALUE, 1, true},          {"--salt", OPTION_VALUE, 1, false},
                                             {"--salt-id", OPTION_VALUE, 1, false},       {"--spec", OPTION_VALUE, 1, false},
                                             {"--applicability", OPTION_VALUE, 1, false}, {"--regressions", OPTION_VALUE, 1, false},
                                             {"--tier", OPTION_VALUE, 1, false},          {"--out", OPTION_VALUE, 1, false}};

static const struct option_parser parser = {"rigor sim",
                                            "usage: rigor sim [-h] --results RESULTS --policy POLICY --facts FACTS\n"
                                            "                 [--salt SALT] [--salt-id SALT_ID] [--spec SPEC]\n"
                                            "                 [--applicability T.json] [--regressions REGRESSIONS]\n"
                                            "                 [--tier {merge,nightly}] [--out OUT]\n",
                                            options, OPTIONS};

static const char *const tiers[] = {"merge", "nightly"};
static const struct option_choice tier_choice = {TIER, tiers, 2};

static bool run(struct command *command, int *exit_code)
{
    const char *tier = command_option(command, TIER);
    const char *table = command_option(command, APPLICABILITY);
    const struct sim_inputs inputs = {.policy = command_option(command, POLICY),
                                      .facts = command_option(command, FACTS),
                                      .results = command_option(command, RESULTS),
                                      .applicability = table == NULL || table[0] == '\0' ? NULL : table,
                                      .spec = command_option(command, SPEC),
                                      .salt = command_option(command, SALT),
                                      .salt_id = command_option(command, SALT_IDENT),
                                      .regressions = command_option(command, REGRESSIONS),
                                      .tier = json_literal(command_arena(command), tier != NULL ? tier : "nightly")};
    gate_report_start(command, "sim", command_option(command, OUT));
    return sim_report(&command->context, &inputs) && gate_report_finish(command, exit_code);
}

const struct command_entry sim_command = {"sim", NULL, &parser, &tier_choice, run};
