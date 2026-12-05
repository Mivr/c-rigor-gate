#include "ratchet_command.h"

#include "approval_options.h"
#include "file_io.h"
#include "gate_report.h"
#include "native_text.h"
#include "ratchet.h"
#include "toml_document.h"

enum { BEFORE, AFTER, SPEC, OUT, APPROVALS, ALLOWED, HUMANS, REPOSITORY, HEAD, OPTIONS };

static const struct option_spec options[] = {
    {"--old", OPTION_VALUE, 1, true},         {"--new", OPTION_VALUE, 1, true},
    {"--spec", OPTION_VALUE, 1, true},        {"--out", OPTION_VALUE, 1, false},
    {"--approvals", OPTION_VALUE, 1, false},  {"--allowed-signers", OPTION_VALUE, 1, false},
    {"--human-signers", OPTION_VALUE, 1, false}, {"--repo", OPTION_VALUE, 1, false},
    {"--head", OPTION_VALUE, 1, false}};

static const struct option_parser parser = {"rigor ratchet",
                                            "usage: rigor ratchet [-h] --old OLD --new NEW --spec SPEC [--out OUT]\n"
                                            "                     [--approvals APPROVALS]\n"
                                            "                     [--allowed-signers ALLOWED_SIGNERS]\n"
                                            "                     [--human-signers HUMAN_SIGNERS]\n"
                                            "                     [--repo REPO] [--head HEAD]\n",
                                            options, OPTIONS};

static bool read_table(struct command *command, size_t option, struct json_value **table)
{
    enum { SPEC_FRAMES = 1 };
    struct pyaccess access = judge_access(&command->context);
    struct toml_input input = {{"", 0}, option == SPEC ? SPEC_FRAMES : 0};
    return file_read(access.arena, command_option(command, option), &input.bytes, access.failure) &&
           toml_document_parse(access, input, command_option_text(command, option), table);
}

static bool read_spec(struct command *command, struct ratchet_leaves *spec)
{
    struct json_value *table = NULL;
    if (!read_table(command, SPEC, &table)) {
        return false;
    }
    if (table->count == 0) {
        return judge_internal_error(&command->context, text_of("ratchet spec is empty"));
    }
    return ratchet_keys_spec(judge_access(&command->context), table, spec);
}

static bool read_values(struct command *command, size_t option, const struct ratchet_leaves *spec, struct ratchet_leaves *values)
{
    struct json_value *table = NULL;
    return read_table(command, option, &table) && ratchet_keys_flatten(judge_access(&command->context), table, spec, values);
}

static bool run(struct command *command, int *exit_code)
{
    struct ratchet_leaves spec;
    struct ratchet_leaves values[2];
    struct ratchet_tables tables;
    struct approval_set approvals;
    struct approval_options from = {command_option(command, APPROVALS), command_option(command, ALLOWED), command_option(command, HUMANS),
                                    command_option(command, REPOSITORY), command_option(command, HEAD)};
    gate_report_start(command, "ratchet", command_option(command, OUT));
    if (!read_spec(command, &spec) || !read_values(command, BEFORE, &spec, &values[0]) || !read_values(command, AFTER, &spec, &values[1])) {
        return false;
    }
    struct ratchet_leaves every[3] = {spec, values[0], values[1]};
    if (!ratchet_keys_distinct(judge_access(&command->context), every, 3)) {
        return false;
    }
    ratchet_tables_build(command_arena(command), &spec, values, &tables);
    return approval_options_load(command, from, &approvals) &&
           ratchet_judge(&command->context, &tables, text_after_last(command_option_text(command, AFTER), '/'), &approvals) &&
           gate_report_finish(command, exit_code);
}

const struct command_entry ratchet_command = {"ratchet", NULL, &parser, NULL, run};
