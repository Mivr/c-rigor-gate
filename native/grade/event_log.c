#define _POSIX_C_SOURCE 200809L

#include "event_log.h"

#include "file_io.h"
#include "json_read.h"
#include "json_write.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const known_ends[] = {
    "ActionErrorHandlerExecution", "ActionExecution", "Analysis", "AnalysisStage",
    "BxlDiceInvocation", "BxlEnsureArtifacts", "BxlExecution", "CacheUpload",
    "Command", "CommandCritical", "CqueryUniverseBuild", "CreateOutputSymlinks",
    "DeferredEvaluation", "DeferredPreparationStage", "DepFileUpload", "DiceCleanup",
    "DiceCriticalSection", "DiceStateUpdate", "DiceSynchronizeSection", "ExclusiveCommandWait",
    "ExecutorStage", "FileWatcher", "FinalMaterialization", "Load",
    "LoadPackage", "MatchDepFiles", "Materialization", "ReUpload",
    "ResolveQueries", "SpanCancelled"};

static const char *const gate_only_kinds[] = {"bin2c", "c_calls", "c_facts", "c_structure", "catalog_scan", "enum2c", "judge", "mutant_list",
                                             "mutant_perf_report", "mutant_report", "original_hash", "po2c", "sim_merge", "sim_report",
                                             "third_party_symbols", "third_party_tree"};

static const char *const starved_kinds[] = {"ctest_results", "mutant_run"};
static const long long starved_exit = 75;

enum { KNOWN_ENDS = sizeof known_ends / sizeof known_ends[0], VERIFICATIONS = 16 };

struct log_reader {
    struct arena *arena;
    struct arena line_arena;
    const char *path;
    struct failure *failure;
    struct event_summary *summary;
    size_t line;
    size_t open_spans;
    enum event_command command;
    bool has_result;
};

static bool refuse(const struct log_reader *reader, const char *why)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "cannot trust the Buck2 event log ");
    buffer_add_string(&message, reader->path);
    buffer_add_string(&message, ", line ");
    buffer_add_unsigned(&message, reader->line);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, why);
    return failure_raise(reader->failure, "InternalError", buffer_text(&message));
}

static const struct json_member *only_member(const struct json_value *value)
{
    return value != NULL && value->kind == JSON_OBJECT && value->count == 1 ? &value->members[0] : NULL;
}

static bool is_known_end(struct text name)
{
    bool known = false;
    for (size_t i = 0; i < KNOWN_ENDS; i++) {
        known = known || text_is(name, known_ends[i]);
    }
    return known;
}

static bool is_cache_hit(const struct json_value *command)
{
    const struct json_value *details = json_get_literal(command, "details");
    const struct json_value *kind = details == NULL ? NULL : json_get_literal(details, "command_kind");
    const struct json_member *how = kind == NULL ? NULL : only_member(json_get_literal(kind, "command"));
    const struct json_value *hit = how == NULL || !text_is(how->key, "RemoteCommand") ? NULL : json_get_literal(how->value, "cache_hit");
    return hit != NULL && hit->kind == JSON_TRUE;
}

static const struct json_value *member_at(const struct json_value *value, const char *const *way, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        value = value == NULL || value->kind != JSON_OBJECT ? NULL : json_get_literal(value, way[i]);
    }
    return value;
}

static bool is_kind_of(const struct json_value *action, const char *const *kinds, size_t count)
{
    const struct json_value *name = json_get_literal(action, "name");
    const struct json_value *kind = name == NULL || name->kind != JSON_OBJECT ? NULL : json_get_literal(name, "category");
    bool found = false;
    for (size_t i = 0; kind != NULL && kind->kind == JSON_STRING && i < count; i++) {
        found = found || text_is(kind->string, kinds[i]);
    }
    return found;
}

static bool is_gate_only(const struct json_value *action)
{
    return is_kind_of(action, gate_only_kinds, sizeof gate_only_kinds / sizeof gate_only_kinds[0]);
}

static bool is_starved(const struct json_value *action, const struct json_value *command)
{
    static const char *const exit_code[] = {"details", "signed_exit_code"};
    const struct json_value *code = member_at(command, exit_code, sizeof exit_code / sizeof exit_code[0]);
    bool starved = code != NULL && code->kind == JSON_INTEGER && code->integer == starved_exit;
    return starved && is_kind_of(action, starved_kinds, sizeof starved_kinds / sizeof starved_kinds[0]);
}

static bool is_programs_failure(const struct json_value *action, const struct json_value *command)
{
    const struct json_member *status = command == NULL ? NULL : only_member(json_get_literal(command, "status"));
    return status != NULL && !is_starved(action, command) && (text_is(status->key, "Failure") || (text_is(status->key, "Timeout") && !is_gate_only(action)));
}

static bool note_farm_failure(struct log_reader *reader, const struct json_value *action, const struct json_value *command)
{
    struct event_summary *summary = reader->summary;
    const struct json_value *status = command == NULL ? NULL : json_get_literal(command, "status");
    const struct json_value *name = json_get_literal(action, "name");
    struct buffer text;
    if (summary->farm_failure.length > 0) {
        return true;
    }
    buffer_start(&text, reader->arena);
    if (name != NULL && !json_write_canonical(&text, name, reader->failure)) {
        return false;
    }
    buffer_add_string(&text, status == NULL ? " without a command" : " ");
    if (status != NULL && !json_write_canonical(&text, status, reader->failure)) {
        return false;
    }
    summary->farm_failure = buffer_text(&text);
    return true;
}

static bool is_boolean(const struct json_value *value)
{
    return value != NULL && (value->kind == JSON_TRUE || value->kind == JSON_FALSE);
}

static bool is_string(const struct json_value *value)
{
    return value != NULL && value->kind == JSON_STRING;
}

static struct text platform_of(const struct json_value *action)
{
    static const char *const way[] = {"key", "owner", "TargetLabel", "configuration", "full_name"};
    const struct json_value *value = member_at(action, way, sizeof way / sizeof way[0]);
    struct text name = value == NULL || value->kind != JSON_STRING ? text_of("") : text_after_last(value->string, ':');
    const char *hash = name.length == 0 ? NULL : memchr(name.bytes, '#', name.length);
    return hash == NULL ? name : (struct text){name.bytes, (size_t)(hash - name.bytes)};
}

static struct json_value *counts_of(struct log_reader *reader, struct text platform)
{
    struct arena *arena = reader->arena;
    struct json_value *counts = json_get(reader->summary->platforms, platform);
    if (counts == NULL) {
        counts = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, counts, "executed_actions", json_integer(arena, 0));
        json_put_literal(arena, counts, "cached_actions", json_integer(arena, 0));
        json_put(arena, reader->summary->platforms, (struct text){arena_copy(arena, platform.bytes, platform.length), platform.length}, counts);
    }
    return counts;
}

static void count_command(struct log_reader *reader, const struct json_value *action, const struct json_value *command)
{
    if (command != NULL) {
        bool is_cached = is_cache_hit(command);
        json_get_literal(counts_of(reader, platform_of(action)), is_cached ? "cached_actions" : "executed_actions")->integer++;
        *(is_cached ? &reader->summary->cached : &reader->summary->executed) += 1;
    }
}

static bool is_comparison(const struct json_value *action)
{
    static const char *const category[] = {"name", "category"};
    const struct json_value *what = member_at(action, category, sizeof category / sizeof category[0]);
    bool is_failed_unpacking = what != NULL && json_is_string(what, "fetched_tree") && json_is_truthy(json_get_literal(action, "failed"));
    return is_failed_unpacking || (what != NULL && json_is_string(what, "verify_tree"));
}

static bool keep_verification(struct log_reader *reader, const struct json_value *action, const struct json_value *command)
{
    static const char *const owner[] = {"key", "owner", "TargetLabel", "label", "name"};
    static const char *const exit_code[] = {"details", "signed_exit_code"};
    static const char *const errors[] = {"details", "stderr"};
    struct event_summary *summary = reader->summary;
    const struct json_value *target = member_at(action, owner, sizeof owner / sizeof owner[0]);
    const struct json_value *code = member_at(command, exit_code, sizeof exit_code / sizeof exit_code[0]);
    const struct json_value *said = member_at(command, errors, sizeof errors / sizeof errors[0]);
    if (command == NULL || !is_comparison(action)) {
        return true;
    }
    if (!is_string(target) || !is_string(said) || summary->verification_count == VERIFICATIONS) {
        return refuse(reader, "an odd verification of a tree");
    }
    summary->verifications[summary->verification_count++] = (struct verification){
        buffer_wrapped(reader->arena, "", target->string, ""), buffer_wrapped(reader->arena, "", said->string, ""),
        code != NULL && code->kind == JSON_INTEGER ? code->integer : 0, !is_cache_hit(command), json_is_truthy(json_get_literal(action, "failed"))};
    return true;
}

static bool read_action(struct log_reader *reader, const struct json_value *action)
{
    const struct json_value *commands = json_get_literal(action, "commands");
    const struct json_value *failed = json_get_literal(action, "failed");
    if (commands == NULL || commands->kind != JSON_ARRAY || !is_boolean(failed)) {
        return refuse(reader, "an action without `commands` or `failed`");
    }
    const struct json_value *last = commands->count == 0 ? NULL : commands->items[commands->count - 1];
    if (last != NULL && last->kind != JSON_OBJECT) {
        return refuse(reader, "an odd command");
    }
    count_command(reader, action, last);
    if (failed->kind == JSON_TRUE && !is_programs_failure(action, last) && !note_farm_failure(reader, action, last)) {
        return false;
    }
    return keep_verification(reader, action, last);
}

static bool read_materialization(struct log_reader *reader, const struct json_value *end)
{
    const struct json_value *success = json_get_literal(end, "success");
    const struct json_value *path = json_get_literal(end, "path");
    if (!is_boolean(success) || path == NULL || path->kind != JSON_STRING) {
        return refuse(reader, "an odd materialization");
    }
    if (success->kind == JSON_FALSE && reader->summary->farm_failure.length == 0) {
        reader->summary->farm_failure = buffer_wrapped(reader->arena, "cannot fetch ", path->string, "");
    }
    return true;
}

static bool read_end(struct log_reader *reader, const struct json_value *span)
{
    const struct json_member *end = only_member(json_get_literal(span, "data"));
    if (end == NULL || !is_known_end(end->key)) {
        return refuse(reader, "the end of a span of an unknown kind");
    }
    if (reader->open_spans == 0) {
        return refuse(reader, "more spans end than start");
    }
    reader->open_spans--;
    if (end->value->kind != JSON_OBJECT) {
        return refuse(reader, "the end of a span without data");
    }
    if (text_is(end->key, "Materialization")) {
        return read_materialization(reader, end->value);
    }
    return !text_is(end->key, "ActionExecution") || read_action(reader, end->value);
}

static bool read_event(struct log_reader *reader, const struct json_value *event)
{
    const struct json_member *data = event->kind == JSON_OBJECT ? only_member(json_get_literal(event, "data")) : NULL;
    if (data == NULL || data->value->kind != JSON_OBJECT) {
        return refuse(reader, "an event without data");
    }
    if (text_is(data->key, "SpanStart")) {
        reader->open_spans++;
        return true;
    }
    if (text_is(data->key, "SpanEnd")) {
        return read_end(reader, data->value);
    }
    return text_is(data->key, "Instant") || refuse(reader, "an event of an unknown kind");
}

static bool read_result(struct log_reader *reader, const struct json_value *result)
{
    const struct json_member *response = result->kind == JSON_OBJECT ? only_member(json_get_literal(result, "result")) : NULL;
    const struct json_value *errors = response == NULL || response->value->kind != JSON_OBJECT ? NULL : json_get_literal(response->value, "errors");
    bool is_bxl = reader->command == EVENT_BXL;
    reader->has_result = true;
    if (errors == NULL || errors->kind != JSON_ARRAY || !text_is(response->key, is_bxl ? "bxl_response" : "build_response") ||
        (is_bxl && errors->count > 0)) {
        return refuse(reader, "the command did not end well");
    }
    return true;
}

static bool read_line(struct log_reader *reader, struct text line)
{
    struct json_value *value = NULL;
    struct failure broken;
    failure_clear(&broken);
    if (!json_parse_loose(&reader->line_arena, line, &value, &broken) || value->kind != JSON_OBJECT) {
        return refuse(reader, "not a JSON object");
    }
    if (reader->line == 1) {
        return json_get_literal(value, "trace_id") != NULL || refuse(reader, "no header");
    }
    const struct json_member *entry = only_member(value);
    if (reader->has_result || entry == NULL) {
        return refuse(reader, "something after the result, or an odd entry");
    }
    if (text_is(entry->key, "Result")) {
        return read_result(reader, entry->value);
    }
    return text_is(entry->key, "Event") ? read_event(reader, entry->value) : refuse(reader, "an entry of an unknown kind");
}

static bool read_lines(struct log_reader *reader, FILE *stream)
{
    char *line = NULL;
    size_t capacity = 0;
    bool good = true;
    for (ssize_t length = getline(&line, &capacity, stream); good && length > 0; length = getline(&line, &capacity, stream)) {
        reader->line++;
        arena_open(&reader->line_arena);
        good = line[length - 1] == '\n' ? read_line(reader, (struct text){line, (size_t)length - 1}) : refuse(reader, "cut short");
        arena_close(&reader->line_arena);
    }
    free(line);
    return good;
}

bool event_log_read(struct arena *arena, const struct event_log *log, struct event_summary *summary, struct failure *failure)
{
    struct log_reader reader = {.arena = arena, .path = log->path, .failure = failure, .summary = summary, .command = log->command};
    FILE *stream = fopen(log->path, "rb");
    *summary = (struct event_summary){.platforms = json_new(arena, JSON_OBJECT), .farm_failure = {"", 0}};
    summary->verifications = arena_allocate(arena, VERIFICATIONS * sizeof *summary->verifications);
    if (stream == NULL) {
        return file_os_error(arena, errno, log->path, failure);
    }
    bool good = read_lines(&reader, stream);
    bool unread = ferror(stream) != 0;
    fclose(stream);
    if (!good) {
        return false;
    }
    if (unread || !reader.has_result || reader.open_spans > 0) {
        return refuse(&reader, "it is not whole");
    }
    return true;
}
