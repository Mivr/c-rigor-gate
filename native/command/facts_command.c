#include "facts_command.h"

#include "gate_files.h"
#include "gate_report.h"
#include "modes_judge.h"
#include "semantic_judge.h"
#include "symbols_judge.h"

#include <string.h>

enum { GATE, FACTS, POLICY, MODES, LIBC, THIRD_PARTY, OUT, OPTIONS };

static const struct option_spec options[] = {{"--gate", OPTION_VALUE, 1, false},   {"--facts", OPTION_VALUE, 1, false},
                                             {"--policy", OPTION_VALUE, 1, false}, {"--modes", OPTION_GROUP, 2, false},
                                             {"--libc", OPTION_VALUE, 1, false},   {"--third-party", OPTION_VALUE, 1, false},
                                             {"--out", OPTION_VALUE, 1, false}};

static const struct option_parser parser = {"rigor facts",
                                            "usage: rigor facts [-h] [--gate {semantic-suppressions,symbols}]\n"
                                            "                   [--facts FACTS] [--policy POLICY]\n"
                                            "                   [--modes RELEASE_DIR SAN_DIR] [--libc LIBC]\n"
                                            "                   [--third-party THIRD_PARTY] [--out OUT]\n",
                                            options, OPTIONS};

static const char *const gates[] = {"semantic-suppressions", "symbols"};
static const struct option_choice gate_choice = {GATE, gates, 2};

static bool is_given(const struct command *command, size_t option)
{
    const char *value = command_option(command, option);
    return value != NULL && value[0] != '\0';
}

static bool refuse(struct command *command, const char *message)
{
    return judge_internal_error(&command->context, text_of(message));
}

static void put_count(struct command *command, const char *key, size_t count)
{
    struct arena *arena = command_arena(command);
    json_put_literal(arena, command->context.result->metadata, key, json_integer(arena, (long long)count));
}

static bool compare_modes(struct command *command, int *exit_code)
{
    const struct modes_sides sides = {command_option(command, MODES), command_second_option(command, MODES), "san"};
    struct modes_counts counts = {0, 0};
    gate_report_start(command, "mode-divergence", command_option(command, OUT));
    if (is_given(command, GATE) || is_given(command, FACTS) || is_given(command, POLICY)) {
        return refuse(command, "--modes takes no --gate, --facts or --policy");
    }
    if (!modes_compare(&command->context, &sides, &counts)) {
        return false;
    }
    put_count(command, "targets", counts.targets);
    put_count(command, "units", counts.units);
    return gate_report_finish(command, exit_code);
}

static bool load_inputs(struct command *command, struct facts_inputs *inputs)
{
    struct arena *arena = command_arena(command);
    struct failure *failure = command_failure(command);
    const char *third = command_option(command, THIRD_PARTY);
    return facts_load_directory(arena, command_option(command, FACTS), &inputs->facts, failure) &&
           policy_load(arena, command_option(command, POLICY), &inputs->policy, failure) &&
           policy_ram_budget(arena, policy_ram_budget_beside(arena, command_option(command, POLICY)), &inputs->policy, failure) &&
           (third != NULL || gate_files_third_party((struct signing){arena, failure}, &third)) &&
           third_party_load(arena, third, &inputs->third, failure) && symbols_check_policy(&command->context, inputs);
}

static bool judge_symbols(struct command *command, const struct facts_inputs *inputs)
{
    struct symbol_lists *lists = arena_allocate(command_arena(command), sizeof *lists);
    lists->has_android = false;
    if (command_option(command, LIBC) == NULL) {
        return refuse(command, "the symbols gate needs --libc");
    }
    return facts_load_symbol_list(command_arena(command), command_option(command, LIBC), &lists->libc, command_failure(command)) &&
           symbols_decide(&command->context, inputs, lists);
}

static bool run(struct command *command, int *exit_code)
{
    const char *gate = command_option(command, GATE);
    if (command_option(command, MODES) != NULL) {
        return compare_modes(command, exit_code);
    }
    command->result_path = command_option(command, OUT);
    if (gate != NULL) {
        gate_report_start(command, gate, command->result_path);
    }
    if (!is_given(command, GATE) || !is_given(command, FACTS) || !is_given(command, POLICY)) {
        return refuse(command, "rigor facts needs --gate, --facts and --policy (or --modes)");
    }
    struct facts_inputs *inputs = arena_allocate(command_arena(command), sizeof *inputs);
    inputs->scopes = NULL;
    return load_inputs(command, inputs) &&
           (strcmp(gate, gates[0]) == 0 ? semantic_decide(&command->context, inputs) : judge_symbols(command, inputs)) &&
           gate_report_finish(command, exit_code);
}

const struct command_entry facts_command = {"facts", NULL, &parser, &gate_choice, run};
