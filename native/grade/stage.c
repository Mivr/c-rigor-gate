#include "stage.h"

#include "directory.h"
#include "files.h"
#include "inputs.h"
#include "json_read.h"
#include "json_write.h"
#include "layout_text.h"
#include "repo_path.h"
#include "sha256.h"
#include "stage_attempt.h"
#include "third_party.h"
#include "tree_daemon.h"

#include <string.h>

enum { FIXED_WORDS = 12, TAIL_BYTES = 2000, EXIT_INFRASTRUCTURE = 2 };

static const char plan_name[] = "plan.bzl";

static bool list_if_there(const struct grading *grading, const char *directory, struct directory_listing *listing)
{
    struct failure problem;
    failure_clear(&problem);
    *listing = (struct directory_listing){NULL, 0};
    return directory_list(grading->arena, directory, listing, &problem) || strcmp(problem.kind, "FileNotFoundError") == 0 ||
           failure_raise(grading->failure, problem.kind, problem.message);
}

static bool names_in(const struct grading *grading, const char *directory, const char *more, struct json_value **names)
{
    struct directory_listing listing;
    struct text_set set;
    if (!list_if_there(grading, directory, &listing)) {
        return false;
    }
    struct text *items = arena_allocate(grading->arena, (listing.count + 1) * sizeof *items);
    for (size_t i = 0; i < listing.count; i++) {
        items[i] = listing.names[i];
    }
    items[listing.count] = text_of(more == NULL ? "" : more);
    text_set_build(grading->arena, items, listing.count + (more == NULL ? 0 : 1), &set);
    *names = text_set_json(grading->arena, &set);
    return true;
}

static bool put_archive(const struct grading *grading, const char *directory, struct text name, struct json_value *archives)
{
    struct json_value *about = json_get(grading->archives, text_of(directory_join(grading->arena, directory, name)));
    if (about == NULL) {
        return grading_refuse(grading, "an input archive that the driver did not pack: ", name);
    }
    json_put(grading->arena, archives, name, about);
    return true;
}

static bool put_archives(const struct grading *grading, const struct stage *stage, const struct json_value *inputs)
{
    const char *directory = tree_path(grading, stage->tree, "grade/inputs");
    struct json_value *archives = json_new(grading->arena, JSON_OBJECT);
    for (size_t i = 0; i < inputs->count; i++) {
        struct text name = inputs->items[i]->string;
        if (text_ends_with(name, text_of(".tar")) && !put_archive(grading, directory, name, archives)) {
            return false;
        }
    }
    json_put_literal(grading->arena, stage->plan, "archives", archives);
    return true;
}

static bool put_names(const struct grading *grading, const struct stage *stage)
{
    struct json_value *inputs = NULL;
    struct json_value *packages = NULL;
    const char *generated = directory_join(grading->arena, tree_path(grading, stage->tree, "grade"), grading->options.cell);
    if (!names_in(grading, tree_path(grading, stage->tree, "grade/inputs"), plan_name, &inputs) ||
        !names_in(grading, generated, NULL, &packages) || !put_archives(grading, stage, inputs)) {
        return false;
    }
    json_put_literal(grading->arena, stage->plan, "inputs", inputs);
    json_put_literal(grading->arena, stage->plan, "packages", packages);
    return true;
}

static bool put_common(const struct grading *grading, const struct stage *stage)
{
    struct arena *arena = grading->arena;
    struct third_party lists;
    if (!third_party_load(arena, tree_path(grading, stage->tree, "gate/third_party"), &lists, grading->failure) || !put_names(grading, stage)) {
        return false;
    }
    json_put_text(arena, stage->plan, "cell", grading->options.cell);
    json_put_literal(arena, stage->plan, "test_author", json_boolean(arena, grading->is_test_author));
    json_put_text(arena, stage->plan, "tier", grading->options.tier);
    json_put_literal(arena, stage->plan, "trusted", text_set_json(arena, &lists.trusted));
    return true;
}

static bool identify(struct attempt *attempt)
{
    const struct grading *grading = attempt->grading;
    struct buffer named;
    buffer_start(&named, grading->arena);
    buffer_add_string(&named, attempt->stage->name);
    if (!json_write_canonical(&named, attempt->stage->plan, grading->failure)) {
        return false;
    }
    attempt->ident = sha256_text(grading->arena, buffer_text(&named));
    json_put_text(grading->arena, attempt->stage->plan, "id", attempt->ident);
    return true;
}

bool stage_attempt_plan(struct attempt *attempt)
{
    const struct grading *grading = attempt->grading;
    const struct stage *stage = attempt->stage;
    struct buffer text;
    struct buffer file;
    if (!put_common(grading, stage) || !identify(attempt)) {
        return false;
    }
    buffer_start(&text, grading->arena);
    buffer_start(&file, grading->arena);
    buffer_add_string(&file, "PLAN = ");
    if (!json_write_canonical(&text, stage->plan, grading->failure) ||
        !json_write_canonical(&file, json_string(grading->arena, buffer_text(&text)), grading->failure)) {
        return false;
    }
    buffer_add_byte(&file, '\n');
    const struct input_file input = {plan_name, buffer_text(&file)};
    return inputs_replace(grading, stage->tree, &input);
}

const char *stage_attempt_path(const struct attempt *attempt, const char *suffix)
{
    struct arena *arena = attempt->grading->arena;
    struct text name = buffer_wrapped(arena, "commands/", text_of(attempt->record), suffix);
    return grading_path(attempt->grading, name.bytes);
}

static size_t add_entry(const struct attempt *attempt, struct text *words, size_t count)
{
    words[count++] = buffer_wrapped(attempt->grading->arena, "gate//rules:grade.bxl:", text_of(attempt->stage->name), "");
    if (attempt->part != NULL) {
        words[count++] = text_of("--");
        words[count++] = text_of("--part");
        words[count++] = text_of(attempt->part);
    }
    return count;
}

static size_t add_settings(const struct attempt *attempt, struct text *words, size_t count)
{
    const struct grading *grading = attempt->grading;
    for (size_t i = 0; i < attempt->stage->setting_count; i++) {
        words[count++] = attempt->stage->settings[i];
    }
    words[count++] = text_of("-c");
    words[count++] = buffer_wrapped(grading->arena, "rigor.fuzz_tier=", grading->options.tier, "");
    return count;
}

static bool call_buck(const struct attempt *attempt, struct child_result *result)
{
    const struct grading *grading = attempt->grading;
    const struct stage *stage = attempt->stage;
    struct text *words = arena_allocate(grading->arena, (FIXED_WORDS + stage->setting_count) * sizeof *words);
    const char *const fixed[] = {"bxl", "--target-platforms", "toolchains//:linux_release", "--event-log", attempt->log};
    size_t count = 0;
    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
        words[count++] = text_of(fixed[i]);
    }
    count = add_settings(attempt, words, count);
    if (grading->options.uncached) {
        words[count++] = text_of("--no-remote-cache");
    }
    count = add_entry(attempt, words, count);
    const struct buck_call buck = {stage->tree, words, count};
    return tree_buck_run(grading, &buck, result);
}

static struct text tail_of(struct arena *arena, struct text output)
{
    size_t skipped = output.length > TAIL_BYTES ? output.length - TAIL_BYTES : 0;
    return layout_replaced(arena, (struct text){output.bytes + skipped, output.length - skipped});
}

static bool refuse_command(const struct attempt *attempt, const char *what, struct text detail)
{
    struct buffer message;
    buffer_start(&message, attempt->grading->arena);
    buffer_add_string(&message, "the Buck2 command `");
    buffer_add_string(&message, attempt->record);
    buffer_add_string(&message, "` ");
    buffer_add_string(&message, what);
    buffer_add_text(&message, detail);
    return failure_raise(attempt->grading->failure, "InternalError", buffer_text(&message));
}

static bool refuse_code(const struct attempt *attempt, const struct child_result *result)
{
    struct buffer detail;
    buffer_start(&detail, attempt->grading->arena);
    buffer_add_signed(&detail, result->code);
    buffer_add_string(&detail, ": ");
    buffer_add_text(&detail, tail_of(attempt->grading->arena, result->errors));
    return refuse_command(attempt, "ended with exit ", buffer_text(&detail));
}

static bool read_answer(const struct attempt *attempt, struct text output, struct stage_answer *answer)
{
    const struct grading *grading = attempt->grading;
    struct json_value *document = NULL;
    struct failure broken;
    failure_clear(&broken);
    if (!json_parse(grading->arena, output, &document, &broken) || document->kind != JSON_OBJECT) {
        return refuse_command(attempt, "did not answer with a JSON object", text_of(""));
    }
    const struct json_value *plan = json_get_literal(document, "plan");
    if (plan == NULL || plan->kind != JSON_STRING || !text_equal(plan->string, attempt->ident)) {
        return refuse_command(attempt, "read another plan", text_of(""));
    }
    answer->document = document;
    return true;
}

static bool accept_events(struct attempt *attempt, const struct event_summary *events)
{
    attempt->why = events->farm_failure;
    if (events->farm_failure.length != 0) {
        return refuse_command(attempt, "lost the farm: ", events->farm_failure);
    }
    return !attempt->grading->options.uncached || events->cached == 0 ||
           refuse_command(attempt, "of an uncached grade took actions from the cache", text_of(""));
}

bool stage_attempt_launch(const struct attempt *attempt, struct child_result *result)
{
    const struct grading *grading = attempt->grading;
    return file_remove_if_present(grading->arena, attempt->log, grading->failure) && call_buck(attempt, result) &&
           file_write_atomic(grading->arena, stage_attempt_path(attempt, ".out"), result->output, grading->failure) &&
           file_write_atomic(grading->arena, stage_attempt_path(attempt, ".err"), result->errors, grading->failure);
}

bool stage_attempt_finish(struct attempt *attempt, const struct child_result *result, struct stage_answer *answer)
{
    const struct grading *grading = attempt->grading;
    if (result->code != 0) {
        attempt->why = result->code == EXIT_INFRASTRUCTURE ? text_of("exit 2") : attempt->why;
        return refuse_code(attempt, result);
    }
    const struct event_log log = {attempt->log, EVENT_BXL};
    return event_log_read(grading->arena, &log, &answer->events, grading->failure) && accept_events(attempt, &answer->events) &&
           read_answer(attempt, result->output, answer);
}

static bool try_once(struct attempt *attempt, struct stage_answer *answer)
{
    struct child_result result;
    attempt->why = text_of("");
    return stage_attempt_launch(attempt, &result) && stage_attempt_finish(attempt, &result, answer);
}

void stage_attempt_open(const struct grading *grading, const struct stage *stage, const char *part, struct attempt *attempt)
{
    *attempt = (struct attempt){.grading = grading, .stage = stage, .record = stage->name, .part = part, .why = text_of("")};
    if (part != NULL) {
        attempt->record = buffer_wrapped(grading->arena, stage->name, text_of("-"), part).bytes;
    }
    attempt->log = stage_attempt_path(attempt, ".json-lines");
}

bool stage_attempt_print_retry(const struct attempt *attempt)
{
    struct buffer line;
    buffer_start(&line, attempt->grading->arena);
    buffer_add_string(&line, attempt->record);
    buffer_add_string(&line, ": the farm failed, one more try: ");
    buffer_add_text(&line, attempt->why);
    return command_print(attempt->grading->command, &line);
}

bool stage_run(const struct grading *grading, const struct stage *stage, struct stage_answer *answer)
{
    struct attempt attempt;
    bool is_first = text_is(text_of(stage->name), "first");
    stage_attempt_open(grading, stage, NULL, &attempt);
    answer->tree = stage->tree;
    if (!stage_attempt_plan(&attempt)) {
        return false;
    }
    if (try_once(&attempt, answer)) {
        return true;
    }
    if (is_first || attempt.why.length == 0) {
        return false;
    }
    failure_clear(grading->failure);
    return stage_attempt_print_retry(&attempt) && try_once(&attempt, answer);
}

const struct json_value *stage_answer_about(const struct stage_answer *answer, const char *what, const char *gate)
{
    const struct json_value *part = answer->document == NULL ? NULL : json_get_literal(answer->document, what);
    return part == NULL || part->kind != JSON_OBJECT ? NULL : json_get_literal(part, gate);
}

const char *stage_output(const struct grading *grading, const struct stage_answer *answer, const struct json_value *where)
{
    if (where == NULL || where->kind != JSON_STRING || repo_path_unsafe_reason(where->string) != NULL ||
        !text_starts_with(where->string, text_of("buck-out/"))) {
        return NULL;
    }
    return directory_join(grading->arena, grading_path(grading, answer->tree), where->string);
}
