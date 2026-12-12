#include "baselines_apply.h"
#include "baselines_snapshot.h"
#include "bundle_snapshot.h"
#include "child.h"
#include "command.h"
#include "file_io.h"
#include "cli.h"
#include "json_write.h"
#include "native_text.h"
#include "signatures.h"
#include "verdict_grade.h"
#include "verdict_snapshot.h"

#include <stdio.h>
#include <string.h>

static const struct option_spec probe_options[] = {{"--request", OPTION_VALUE, 1, true}};
static const struct option_parser probe_parser = {"probe", "usage: probe NAME --request REQUEST\n", probe_options, 1};

static bool read_request(struct command *command, struct json_value **request)
{
    return judge_read_json(&command->context, command_option(command, 0), request);
}

static const char *path_of(struct command *command, const struct json_value *request, const char *key)
{
    const struct json_value *value = json_get_literal(request, key);
    bool absent = value == NULL || value->kind != JSON_STRING;
    return absent ? NULL : arena_copy(command_arena(command), value->string.bytes, value->string.length);
}

static struct text text_member(const struct json_value *request, const char *key)
{
    const struct json_value *value = json_get_literal(request, key);
    return value == NULL ? text_of("") : value->string;
}

static bool print_bytes(struct command *command, struct text bytes)
{
    buffer_add_text(&command->out, bytes);
    return true;
}

static bool run_snapshot(struct command *command, int *exit_code)
{
    struct json_value *request = NULL;
    struct text digest;
    struct pyaccess access = {command_arena(command), command_failure(command)};
    *exit_code = EXIT_PASS;
    return read_request(command, &request) &&
           baselines_snapshot(access, path_of(command, request, "product"), path_of(command, request, "destination"), &digest) &&
           print_bytes(command, digest);
}

static bool run_apply(struct command *command, int *exit_code)
{
    struct json_value *request = NULL;
    struct text bytes;
    *exit_code = EXIT_PASS;
    if (!read_request(command, &request)) {
        return false;
    }
    const struct json_value *given = json_get_literal(request, "result");
    struct gate_result result = {text_member(given, "gate"), json_get_literal(given, "findings"), json_get_literal(given, "metadata")};
    struct baseline_grade grade = {path_of(command, request, "baselines"), path_of(command, request, "approvals"),
                                   path_of(command, request, "resolved"), text_member(request, "product"), text_member(request, "head")};
    return baselines_apply(&command->context, &grade, &result) &&
           result_bytes(command_arena(command), &result, &bytes, command_failure(command)) && print_bytes(command, bytes);
}

static bool is_set(const struct json_value *request, const char *key)
{
    const struct json_value *value = json_get_literal(request, key);
    return value != NULL && value->kind == JSON_TRUE;
}

static bool run_grade(struct command *command, int *exit_code)
{
    struct json_value *request = NULL;
    if (!read_request(command, &request)) {
        return false;
    }
    struct verdict_grade grade = {
        .place = {path_of(command, request, "order_file"), path_of(command, request, "results"), path_of(command, request, "out"), NULL},
        .facts = {json_get_literal(request, "inputs"), path_of(command, request, "tree"), text_member(request, "gate_sha"),
                  text_member(request, "product"), text_member(request, "tier"), is_set(request, "gate_clean"), is_set(request, "uncached")},
        .order = text_member(request, "order"),
        .check_classes = text_member(request, "check_classes"),
        .head = text_member(request, "head"),
        .approvals = path_of(command, request, "approvals"),
        .resolved = path_of(command, request, "resolved"),
        .sign_key = path_of(command, request, "sign_key")};
    return verdict_grade_write(command, &grade, exit_code);
}

static bool run_sign(struct command *command, int *exit_code)
{
    struct json_value *request = NULL;
    struct signing signing = {command_arena(command), command_failure(command)};
    struct text written;
    *exit_code = EXIT_PASS;
    return read_request(command, &request) && file_read(signing.arena, path_of(command, request, "path"), &written, signing.failure) &&
           signatures_sign_verdict(signing, path_of(command, request, "key"), written, path_of(command, request, "path"));
}

static void put_path(struct command *command, struct json_value *object, const char *key, const char *path)
{
    struct arena *arena = command_arena(command);
    json_put_literal(arena, object, key, path == NULL ? json_new(arena, JSON_NULL) : json_string(arena, native_text_decode(arena, path)));
}

static bool print_snapshot(struct command *command, const struct verdict_sources *sources, struct json_value *hashes)
{
    struct json_value *answer = json_new(command_arena(command), JSON_OBJECT);
    struct text bytes;
    put_path(command, answer, "task", sources->task);
    put_path(command, answer, "product", sources->product);
    put_path(command, answer, "approvals", sources->approvals);
    put_path(command, answer, "allowed_signers", sources->allowed_signers);
    put_path(command, answer, "human_signers", sources->human_signers);
    put_path(command, answer, "sim_salt", sources->sim_salt);
    put_path(command, answer, "order_file", sources->order_file);
    put_path(command, answer, "check_classes", sources->check_classes);
    put_path(command, answer, "baselines", sources->baselines);
    json_put_literal(command_arena(command), answer, "hashes", hashes);
    return json_canonical_bytes(command_arena(command), answer, &bytes, command_failure(command)) && print_bytes(command, bytes);
}

static bool run_inputs(struct command *command, int *exit_code)
{
    struct json_value *request = NULL;
    struct json_value *hashes = NULL;
    *exit_code = EXIT_PASS;
    if (!read_request(command, &request)) {
        return false;
    }
    struct verdict_sources sources = {path_of(command, request, "task"), path_of(command, request, "product"),
                                      path_of(command, request, "approvals"), path_of(command, request, "allowed_signers"),
                                      path_of(command, request, "human_signers"), path_of(command, request, "sim_salt"),
                                      path_of(command, request, "order_file"), path_of(command, request, "check_classes"), NULL};
    return verdict_snapshot(judge_access(&command->context), path_of(command, request, "work"), &sources, &hashes) &&
           print_snapshot(command, &sources, hashes);
}

static struct perf_expected expected_of(struct command *command, const struct json_value *request)
{
    const struct json_value *listed = json_get_literal(request, "listed");
    struct perf_expected expected = {text_member(request, "product"), {NULL, 0}};
    struct text *labels = arena_allocate(command_arena(command), (listed->count + 1) * sizeof *labels);
    for (size_t i = 0; i < listed->count; i++) {
        labels[i] = listed->items[i]->string;
    }
    text_set_build(command_arena(command), labels, listed->count, &expected.listed);
    return expected;
}

static bool take_bundle(struct command *command, const struct json_value *request, struct json_value **digest)
{
    struct copied_file place = {path_of(command, request, "source"), path_of(command, request, "destination")};
    struct perf_expected expected = expected_of(command, request);
    const struct json_value *kind = json_get_literal(request, "kind");
    struct witness_bundle witness;
    if (json_is_string(kind, "oracle")) {
        return bundle_snapshot_oracle(&command->context, place, expected.product, digest);
    }
    return json_is_string(kind, "perf") ? bundle_snapshot_perf(&command->context, place, &expected, digest)
                                        : bundle_snapshot_witness(&command->context, place, &witness, digest);
}

static bool run_bundle(struct command *command, int *exit_code)
{
    struct json_value *request = NULL;
    struct json_value *digest = NULL;
    *exit_code = EXIT_PASS;
    return read_request(command, &request) && take_bundle(command, request, &digest) &&
           (digest->kind == JSON_NULL || print_bytes(command, digest->string));
}

static const struct command_entry probes[] = {{"baselines-snapshot", NULL, &probe_parser, NULL, run_snapshot},
                                              {"baselines-apply", NULL, &probe_parser, NULL, run_apply},
                                              {"verdict-inputs", NULL, &probe_parser, NULL, run_inputs},
                                              {"verdict-grade", NULL, &probe_parser, NULL, run_grade},
                                              {"verdict-sign", NULL, &probe_parser, NULL, run_sign},
                                              {"bundle-snapshot", NULL, &probe_parser, NULL, run_bundle}};

int main(int argument_count, char **arguments)
{
    const struct options_parent parent = {"probe", "usage: probe NAME\n", NULL};
    child_seal_descriptors();
    for (size_t i = 0; argument_count > 1 && i < sizeof probes / sizeof probes[0]; i++) {
        if (strcmp(arguments[1], probes[i].name) == 0) {
            return command_execute(&probes[i], &parent, (struct arguments){arguments + 2, (size_t)argument_count - 2});
        }
    }
    fputs("probe: no such probe\n", stderr);
    return EXIT_ERROR;
}
