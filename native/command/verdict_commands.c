#include "verdict_commands.h"

#include "cli.h"
#include "file_io.h"
#include "files.h"
#include "native_text.h"
#include "verdict_check.h"
#include "verdict_grade.h"
#include "verdict_inputs.h"
#include "verdict_lines.h"
#include "verdict_write.h"

enum { VERDICT_ORDER, VERDICT_CHECK_CLASSES, VERDICT_RESULTS, VERDICT_OUT, VERDICT_OPTIONS };
enum { VERIFY_VERDICT, VERIFY_SIGNATURE, VERIFY_ALLOWED, VERIFY_EXPECTED, VERIFY_UNCACHED = VERIFY_EXPECTED + EXPECT_COUNT, VERIFY_TIER, VERIFY_OPTIONS };

static const struct option_spec verdict_options[] = {
    {"--order", OPTION_VALUE, 1, true}, {"--check-classes", OPTION_VALUE, 1, true}, {"--results", OPTION_VALUE, 1, true}, {"--out", OPTION_VALUE, 1, true}};
static const struct option_spec verify_options[] = {
    {"--verdict", OPTION_VALUE, 1, true},
    {"--signature", OPTION_VALUE, 1, false},
    {"--allowed-signers", OPTION_VALUE, 1, true},
    {"--expect-head", OPTION_VALUE, 1, false},
    {"--expect-gate", OPTION_VALUE, 1, false},
    {"--expect-policy-sha", OPTION_VALUE, 1, false},
    {"--expect-witness-sha", OPTION_VALUE, 1, false},
    {"--expect-oracle-sha", OPTION_VALUE, 1, false},
    {"--expect-perf-sha", OPTION_VALUE, 1, false},
    {"--expect-sim-salt-id", OPTION_VALUE, 1, false},
    {"--expect-sim-spec-sha", OPTION_VALUE, 1, false},
    {"--expect-baselines-sha", OPTION_VALUE, 1, false},
    {"--expect-worker-image", OPTION_VALUE, 1, false},
    {"--expect-architecture-sha", OPTION_VALUE, 1, false},
    {"--expect-decoupling-sha", OPTION_VALUE, 1, false},
    {"--expect-decoupling-baseline-sha", OPTION_VALUE, 1, false},
    {"--require-uncached", OPTION_FLAG, 0, false},
    {"--require-tier", OPTION_VALUE, 1, false}};

static const struct option_parser verdict_parser = {"rigor verdict",
                                                    "usage: rigor verdict [-h] --order ORDER --check-classes CHECK_CLASSES\n"
                                                    "                     --results RESULTS --out OUT\n",
                                                    verdict_options, VERDICT_OPTIONS};
static const struct option_parser verify_parser = {"rigor verify",
                                                   "usage: rigor verify [-h] --verdict VERDICT [--signature SIGNATURE]\n"
                                                   "                    --allowed-signers ALLOWED_SIGNERS\n"
                                                   "                    [--expect-head EXPECT_HEAD] [--expect-gate EXPECT_GATE]\n"
                                                   "                    [--expect-policy-sha EXPECT_POLICY_SHA]\n"
                                                   "                    [--expect-witness-sha EXPECT_WITNESS_SHA]\n"
                                                   "                    [--expect-oracle-sha EXPECT_ORACLE_SHA]\n"
                                                   "                    [--expect-perf-sha EXPECT_PERF_SHA]\n"
                                                   "                    [--expect-sim-salt-id EXPECT_SIM_SALT_ID]\n"
                                                   "                    [--expect-sim-spec-sha EXPECT_SIM_SPEC_SHA]\n"
                                                   "                    [--expect-baselines-sha EXPECT_BASELINES_SHA]\n"
                                                   "                    [--expect-worker-image EXPECT_WORKER_IMAGE]\n"
                                                   "                    [--expect-architecture-sha EXPECT_ARCHITECTURE_SHA]\n"
                                                   "                    [--expect-decoupling-sha EXPECT_DECOUPLING_SHA]\n"
                                                   "                    [--expect-decoupling-baseline-sha EXPECT_DECOUPLING_BASELINE_SHA]\n"
                                                   "                    [--require-uncached] [--require-tier {merge,nightly}]\n",
                                                   verify_options, VERIFY_OPTIONS};
static const struct option_choice tier_choice = {VERIFY_TIER, verdict_tiers, VERDICT_TIER_COUNT};

static bool run_verdict(struct command *command, int *exit_code)
{
    struct pyaccess access = judge_access(&command->context);
    struct verdict_place place = {command_option(command, VERDICT_ORDER), command_option(command, VERDICT_RESULTS),
                                  command_option(command, VERDICT_OUT), NULL};
    struct verdict_grade grade = {.place = place};
    struct gate_documents documents;
    struct json_value *core = NULL;
    command->result_path = place.out;
    if (!file_read(access.arena, place.order_file, &grade.order, access.failure) ||
        !file_read(access.arena, command_option(command, VERDICT_CHECK_CLASSES), &grade.check_classes, access.failure) ||
        !verdict_grade_core(access, &grade, &documents, &core)) {
        return false;
    }
    *exit_code = verdict_passes(core) ? EXIT_PASS : EXIT_FAIL;
    return verdict_write(command, &place, &documents, core) && verdict_print(command, core, "");
}

static struct text optional_text(const struct command *command, size_t option)
{
    return command_option(command, option) == NULL ? (struct text){NULL, 0} : command_option_text(command, option);
}

static void read_request(const struct command *command, struct verdict_request *request)
{
    const char *signature = command_option(command, VERIFY_SIGNATURE);
    bool given = signature != NULL && signature[0] != '\0';
    request->signature = given ? signature : files_with_suffix(command_arena(command), command_option(command, VERIFY_VERDICT), ".sig");
    request->allowed_signers = command_option(command, VERIFY_ALLOWED);
    request->require_uncached = options_has(&command->options, VERIFY_UNCACHED);
    request->tier = optional_text(command, VERIFY_TIER);
    for (size_t i = 0; i < EXPECT_COUNT; i++) {
        request->expected[i] = optional_text(command, VERIFY_EXPECTED + i);
    }
}

static bool print_problems(struct command *command, const struct json_value *problems)
{
    for (size_t i = 0; i < problems->count; i++) {
        struct buffer line;
        command_message(command, &line);
        buffer_add_string(&line, "rigor verify: REJECTED: ");
        buffer_add_text(&line, problems->items[i]->string);
        if (!command_print(command, &line)) {
            return false;
        }
    }
    return true;
}

static bool run_verify(struct command *command, int *exit_code)
{
    struct signing signing = {command_arena(command), command_failure(command)};
    struct json_value *problems = json_new(signing.arena, JSON_ARRAY);
    struct verdict_request request;
    read_request(command, &request);
    if (!file_read(signing.arena, command_option(command, VERIFY_VERDICT), &request.data, signing.failure) ||
        !verdict_check(signing, &request, problems) || !verdict_lines_print(command, request.data) || !print_problems(command, problems)) {
        return false;
    }
    *exit_code = problems->count > 0 ? EXIT_FAIL : EXIT_PASS;
    return problems->count > 0 || verdict_lines_accept(command, request.data);
}

const struct command_entry verdict_command = {"verdict", NULL, &verdict_parser, NULL, run_verdict};
const struct command_entry verify_command = {"verify", NULL, &verify_parser, &tier_choice, run_verify};
