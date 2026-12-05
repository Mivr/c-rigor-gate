#include "judgement.h"

#include "directory.h"
#include "file_io.h"
#include "json_read.h"
#include "tree_daemon.h"

#include <string.h>

struct judged_files {
    const struct grading *grading;
    const char *gate;
    const char *directory;
    struct text code;
};

static bool refuse(const struct judged_files *files, const char *why)
{
    struct buffer message;
    buffer_start(&message, files->grading->arena);
    buffer_add_string(&message, "the judgement of ");
    buffer_add_string(&message, files->gate);
    buffer_add_byte(&message, ' ');
    buffer_add_string(&message, why);
    return failure_raise(files->grading->failure, "InternalError", buffer_text(&message));
}

bool judgement_is_there(const struct stage_answer *answer, const char *gate)
{
    return stage_answer_about(answer, "judged", gate) != NULL;
}

static bool find_directory(struct judged_files *files, const struct stage_answer *answer)
{
    const struct grading *grading = files->grading;
    files->directory = stage_output(grading, answer, stage_answer_about(answer, "judged", files->gate));
    if (files->directory == NULL) {
        return refuse(files, "is not in an output of Buck2");
    }
    return file_read(grading->arena, directory_join(grading->arena, files->directory, text_of("exit")), &files->code, grading->failure);
}

static bool raise_recorded(const struct judged_files *files, const struct json_value *metadata)
{
    const struct json_value *error = json_get_literal(metadata, "error");
    struct arena *arena = files->grading->arena;
    if (error == NULL || error->kind != JSON_STRING) {
        return refuse(files, "ended with exit 2 and names no error");
    }
    const char *text = arena_copy(arena, error->string.bytes, error->string.length);
    const char *colon = strstr(text, ": ");
    if (colon == NULL) {
        return refuse(files, "names an error without a kind");
    }
    return failure_raise(files->grading->failure, arena_copy(arena, text, (size_t)(colon - text)), text_of(colon + 2));
}

static bool has_shape(const struct json_value *document)
{
    static const char *const names[] = {"findings", "gate", "metadata", "status"};
    bool good = document->kind == JSON_OBJECT && document->count == sizeof names / sizeof names[0];
    for (size_t i = 0; good && i < sizeof names / sizeof names[0]; i++) {
        good = json_get_literal(document, names[i]) != NULL;
    }
    return good && json_get_literal(document, "findings")->kind == JSON_ARRAY && json_get_literal(document, "metadata")->kind == JSON_OBJECT;
}

static bool agrees(const struct judged_files *files, const struct json_value *document, const struct gate_result *result)
{
    bool passes = result_passes(result);
    bool is_named = json_is_string(json_get_literal(document, "gate"), files->gate);
    bool is_status = json_is_string(json_get_literal(document, "status"), passes ? "PASS" : "FAIL");
    bool is_code = text_is(files->code, "2\n") ? !passes : text_is(files->code, passes ? "0\n" : "1\n");
    return is_named && is_status && is_code;
}

static bool read_result(const struct judged_files *files, struct text bytes, struct gate_result *result)
{
    const struct grading *grading = files->grading;
    struct json_value *document = NULL;
    if (!json_parse(grading->arena, bytes, &document, grading->failure)) {
        return false;
    }
    if (!has_shape(document)) {
        return refuse(files, "has not the members of a result");
    }
    *result = (struct gate_result){text_of(files->gate), json_get_literal(document, "findings"), json_get_literal(document, "metadata")};
    if (!agrees(files, document, result)) {
        return refuse(files, "disagrees with itself: its gate, status, findings and exit code do not fit together");
    }
    return !text_is(files->code, "2\n") || raise_recorded(files, result->metadata);
}

static long long count_of(const struct event_summary *events, const struct json_value *platforms, const char *key)
{
    long long total = 0;
    for (size_t i = 0; i < platforms->count; i++) {
        const struct json_value *counts = json_get(events->platforms, platforms->items[i]->string);
        total += counts == NULL ? 0 : json_get_literal(counts, key)->integer;
    }
    return total;
}

static struct json_value *with_counts(struct arena *arena, const struct event_summary *events, const struct json_value *driver)
{
    static const char *const keys[] = {"actions", "executed_actions", "cached_actions"};
    const struct json_value *platforms = json_get_literal(driver, keys[0]);
    struct json_value *counted = json_copy_without(arena, driver, keys, 1);
    for (size_t i = 0; i < counted->count; i++) {
        struct json_member *member = &counted->members[i];
        member->value = member->value->kind == JSON_OBJECT ? with_counts(arena, events, member->value) : member->value;
    }
    for (size_t i = 1; platforms != NULL && json_is_string_list(platforms) && i < sizeof keys / sizeof keys[0]; i++) {
        json_put_literal(arena, counted, keys[i], json_integer(arena, count_of(events, platforms, keys[i])));
    }
    return counted;
}

static bool had_nothing_to_do(const struct gate_result *result)
{
    static const char *const rules[] = {"no-fuzz-targets", "no-sim-targets", "not-applicable"};
    bool nothing = false;
    for (size_t i = 0; i < result->findings->count; i++) {
        const struct json_value *rule = json_get_literal(result->findings->items[i], "rule");
        for (size_t j = 0; rule != NULL && j < sizeof rules / sizeof rules[0]; j++) {
            nothing = nothing || json_is_string(rule, rules[j]);
        }
    }
    return nothing;
}

static bool add_driver(const struct grading *grading, const struct stage_answer *answer, const char *gate, const struct gate_result *result)
{
    const struct json_value *driver = stage_answer_about(answer, "driver", gate);
    if (driver == NULL || had_nothing_to_do(result)) {
        return true;
    }
    return driver->kind == JSON_OBJECT ? judgement_merge(grading, result->metadata, with_counts(grading->arena, &answer->events, driver))
                                       : grading_refuse(grading, "Buck2 answered with odd metadata for ", text_of(gate));
}

bool judgement_read(const struct grading *grading, const struct stage_answer *answer, const char *gate, struct judgement *judgement)
{
    struct judged_files files = {grading, gate, NULL, {NULL, 0}};
    struct text bytes;
    if (!find_directory(&files, answer)) {
        return false;
    }
    judgement->directory = files.directory;
    const char *path = directory_join(grading->arena, files.directory, text_of("result.json"));
    judgement->was_run = path_lexists(path);
    if (!judgement->was_run) {
        return text_is(files.code, "1\n") || refuse(&files, "has no result");
    }
    return file_read(grading->arena, path, &bytes, grading->failure) && read_result(&files, bytes, &judgement->result) &&
           add_driver(grading, answer, gate, &judgement->result);
}

bool judgement_merge(const struct grading *grading, struct json_value *metadata, const struct json_value *driver)
{
    for (size_t i = 0; i < driver->count; i++) {
        struct text key = driver->members[i].key;
        struct json_value *value = driver->members[i].value;
        struct json_value *known = json_get(metadata, key);
        bool deeper = known != NULL && known->kind == JSON_OBJECT && value->kind == JSON_OBJECT;
        if (known != NULL && !deeper) {
            return grading_refuse(grading, "the judge and the driver both have the metadata ", key);
        }
        if (deeper && !judgement_merge(grading, known, value)) {
            return false;
        }
        if (known == NULL) {
            json_put(grading->arena, metadata, key, value);
        }
    }
    return true;
}
