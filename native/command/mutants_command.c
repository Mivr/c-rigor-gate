#include "mutants_command.h"

#include "approval_options.h"
#include "gate_report.h"
#include "mutants_gate.h"
#include "mutants_perf.h"
#include "mutants_table.h"
#include "native_text.h"

enum { RESULTS, POLICY, PERF_RESULTS, PRODUCT_CELL, OUT, APPROVALS, ALLOWED, HUMANS, REPOSITORY, HEAD, OPTIONS };

static const struct option_spec options[] = {{"--results", OPTION_VALUE, 1, true},        {"--policy", OPTION_VALUE, 1, true},
                                             {"--perf-results", OPTION_VALUE, 1, false},  {"--product-cell", OPTION_VALUE, 1, false},
                                             {"--out", OPTION_VALUE, 1, false},           {"--approvals", OPTION_VALUE, 1, false},
                                             {"--allowed-signers", OPTION_VALUE, 1, false}, {"--human-signers", OPTION_VALUE, 1, false},
                                             {"--repo", OPTION_VALUE, 1, false},          {"--head", OPTION_VALUE, 1, false}};

static const struct option_parser parser = {"rigor mutants",
                                            "usage: rigor mutants [-h] --results RESULTS --policy POLICY\n"
                                            "                     [--perf-results PERF_RESULTS]\n"
                                            "                     [--product-cell PRODUCT_CELL] [--out OUT]\n"
                                            "                     [--approvals APPROVALS]\n"
                                            "                     [--allowed-signers ALLOWED_SIGNERS]\n"
                                            "                     [--human-signers HUMAN_SIGNERS]\n"
                                            "                     [--repo REPO] [--head HEAD]\n",
                                            options, OPTIONS};

static bool load(struct command *command, struct gate_material *material)
{
    struct arena *arena = command_arena(command);
    struct judge_context *context = &command->context;
    struct approval_options from = {command_option(command, APPROVALS), command_option(command, ALLOWED), command_option(command, HUMANS),
                                    command_option(command, REPOSITORY), command_option(command, HEAD)};
    const char *cell = command_option(command, PRODUCT_CELL);
    material->product.cell = json_string(arena, native_text_decode(arena, cell != NULL ? cell : "root"));
    if (!mutants_load_reports(context, command_option(command, RESULTS), &material->reports) ||
        !mutants_table_read(context, command_option(command, POLICY), &material->built) ||
        !approval_options_load(command, from, &material->approvals)) {
        return false;
    }
    material->product.packages = mutants_table_packages(arena, &material->built);
    return mutants_load_evidence(context, command_option(command, PERF_RESULTS), &material->evidence);
}

static bool run(struct command *command, int *exit_code)
{
    const struct gate_inputs inputs = {NULL, NULL, NULL, NULL, false};
    struct gate_material material;
    struct gate_answer answer;
    gate_report_start(command, "mutants", command_option(command, OUT));
    if (!load(command, &material) || !mutants_judge_material(&command->context, &inputs, &material, &answer)) {
        return false;
    }
    struct json_value *metadata = command->context.result->metadata;
    json_put_literal(command_arena(command), metadata, "approvals_used", answer.used);
    json_put_literal(command_arena(command), metadata, "approvals_used_by_kind", answer.used_by_kind);
    json_put_literal(command_arena(command), metadata, "modules", answer.summaries);
    return gate_report_finish(command, exit_code);
}

const struct command_entry mutants_command = {"mutants", NULL, &parser, NULL, run};
