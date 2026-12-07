#include "verdict_grade.h"

#include "check_classes.h"
#include "cli.h"
#include "pyrepr.h"
#include "signatures.h"
#include "verdict_unused.h"

static bool unused_approvals(struct command *command, const struct verdict_grade *grade, const struct gate_documents *documents,
                             struct json_value **unused)
{
    struct approval_set approvals;
    *unused = json_new(command_arena(command), JSON_ARRAY);
    return grade->approvals == NULL || grade->head.length == 0 ||
           (approvals_load_resolved(&command->context, grade->resolved, &approvals) &&
            verdict_unused_approvals(&command->context, &approvals, documents, unused));
}

static bool require_inputs(struct command *command, const struct json_value *core, const struct json_value *inputs)
{
    const struct json_value *missing = verdict_inputs_missing(command_arena(command), inputs, VERDICT_FORMAT);
    if (!verdict_passes(core) || missing->count == 0) {
        return true;
    }
    struct buffer message;
    command_message(command, &message);
    buffer_add_string(&message, "a PASS without every input bound: ");
    pyrepr_value(&message, missing);
    return command_refuse(command, &message);
}

static bool bind_grade(struct command *command, const struct verdict_grade *grade, const struct gate_documents *documents, struct json_value *core)
{
    struct arena *arena = command_arena(command);
    struct json_value *unused = NULL;
    struct json_value *inputs = NULL;
    if (!unused_approvals(command, grade, documents, &unused) ||
        !verdict_inputs_build(judge_access(&command->context), &grade->facts, documents, &inputs)) {
        return false;
    }
    json_put_literal(arena, core, "uncached", json_boolean(arena, grade->facts.uncached));
    json_put_literal(arena, core, "unused_approvals", unused);
    json_put_literal(arena, core, "inputs", inputs);
    json_put_literal(arena, core, "format", json_integer(arena, VERDICT_FORMAT));
    return require_inputs(command, core, inputs);
}

bool verdict_grade_core(struct pyaccess access, const struct verdict_grade *grade, struct gate_documents *documents, struct json_value **core)
{
    struct gate_order *order = arena_allocate(access.arena, sizeof *order);
    struct check_table table;
    return verdict_parse_order(access, grade->order, order) && verdict_load_results(access, grade->place.results, order, documents) &&
           check_classes_parse(access, grade->check_classes, order, &table) && verdict_core(access, documents, &table, core);
}

static bool sign_written(struct command *command, const struct verdict_grade *grade, struct text written)
{
    const struct signing signing = {command_arena(command), command_failure(command)};
    struct failure ignored;
    if (grade->sign_key == NULL || signatures_sign_verdict(signing, grade->sign_key, written, grade->place.out)) {
        return true;
    }
    failure_clear(&ignored);
    file_remove_if_present(signing.arena, grade->place.out, &ignored);
    return false;
}

bool verdict_grade_write(struct command *command, const struct verdict_grade *grade, int *exit_code)
{
    struct pyaccess access = judge_access(&command->context);
    struct verdict_place place = grade->place;
    struct text written = {NULL, 0};
    struct gate_documents documents;
    struct json_value *core = NULL;
    place.written = &written;
    if (!verdict_grade_core(access, grade, &documents, &core) || !bind_grade(command, grade, &documents, core) ||
        !verdict_write(command, &place, &documents, core)) {
        return false;
    }
    *exit_code = verdict_passes(core) ? EXIT_PASS : EXIT_FAIL;
    return verdict_print(command, core, grade->facts.uncached ? " (uncached)" : "") && sign_written(command, grade, written);
}
