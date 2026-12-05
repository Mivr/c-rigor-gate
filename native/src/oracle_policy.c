#include "oracle.h"

#include "buffer.h"
#include "file_io.h"
#include "grade_policy.h"
#include "pyrepr.h"
#include "pyvalue.h"
#include "sha256.h"

#include <stdlib.h>
#include <string.h>

enum row_kind { DROP_FIELD, DROP_EFFECT, ROUND_FIELD, ROW_KIND_COUNT };
enum { ROW_COMMON_KEYS = 4 };

static const long long biggest = 1LL << 31;
static const char *const kind_names[ROW_KIND_COUNT] = {"drop-field", "drop-fx", "round-field"};
static const char *const row_keys[ROW_KIND_COUNT][6] = {{"id", "kind", "decision", "reason", "field", NULL},
                                                        {"id", "kind", "decision", "reason", "port", NULL},
                                                        {"id", "kind", "decision", "reason", "field", "to"}};
static const char *const excluded_keys[] = {"trace_id", "reason", "decision"};

struct oracle_file {
    const char *path;
    size_t extra_frames;
};

struct row_reader {
    struct oracle_run *run;
    const struct json_value *row;
    struct text where;
    enum row_kind kind;
    struct text *names[ROW_KIND_COUNT];
    size_t counts[ROW_KIND_COUNT];
};

static bool fail(struct oracle_run *run, const char *where, const char *why)
{
    return oracle_fail(run->context, text_of(where), text_of(why));
}

static bool load_toml(struct oracle_run *run, struct oracle_file file, struct json_value **document, struct json_value **sha)
{
    struct toml_input input = {{"", 0}, file.extra_frames};
    struct toml_wrap wrap = {file.path, " is not valid TOML: ", true};
    if (!file_read(run->context->arena, file.path, &input.bytes, run->context->failure) ||
        !grade_policy_toml(run->context, &wrap, input, document)) {
        return false;
    }
    *sha = json_string(run->context->arena, sha256_text(run->context->arena, input.bytes));
    return true;
}

static bool is_small(const struct json_value *value, long long low)
{
    return value->kind == JSON_INTEGER && value->digits.length == 0 && value->integer >= low && value->integer <= biggest;
}

static bool policy_names(struct oracle_run *run, const struct json_value *document)
{
    const struct json_value *replayer = json_get_literal(document, "replayer");
    const struct json_value *traces = json_get_literal(document, "traces");
    struct text_set distinct;
    if (replayer != NULL && (replayer->kind != JSON_STRING ||
                             (replayer->string.length > 0 && !regex_fullmatch(&run->patterns.label, replayer->string)))) {
        return fail(run, "policy replayer", "must be a target label");
    }
    run->policy.replayer = replayer != NULL ? replayer->string : text_of("");
    if (traces != NULL && pycheck_names(run->context->arena, traces, &run->patterns.trace, &distinct) != PYCHECK_NAMES_VALID) {
        return fail(run, "policy traces", "must be a list of distinct trace ids");
    }
    run->policy.traces = traces != NULL ? traces : json_new(run->context->arena, JSON_ARRAY);
    return true;
}

static bool policy_values(struct oracle_run *run, const struct json_value *document)
{
    static const char *const keys[] = {"required", "replayer", "traces", "excluded_max"};
    if (!pycheck_only_keys(document, (struct name_list){keys, sizeof keys / sizeof keys[0]})) {
        return fail(run, "policy", "may only contain required, replayer, traces and excluded_max");
    }
    const struct json_value *required = json_get_literal(document, "required");
    if (required != NULL && required->kind != JSON_TRUE && required->kind != JSON_FALSE) {
        return fail(run, "policy required", "must be true or false");
    }
    run->policy.required = required != NULL && required->kind == JSON_TRUE;
    if (!policy_names(run, document)) {
        return false;
    }
    const struct json_value *ceiling = json_get_literal(document, "excluded_max");
    if (ceiling != NULL && !is_small(ceiling, 0)) {
        return fail(run, "policy excluded_max", "must be a non-negative integer");
    }
    run->policy.excluded_max = ceiling != NULL ? ceiling->integer : 0;
    return true;
}

bool oracle_load_policy(struct oracle_run *run, const char *path, size_t extra_frames)
{
    struct json_value *document = NULL;
    struct json_value *sha = NULL;
    run->policy.replayer = text_of("");
    run->policy.traces = json_new(run->context->arena, JSON_ARRAY);
    return path == NULL || (load_toml(run, (struct oracle_file){path, extra_frames}, &document, &sha) && policy_values(run, document));
}

static bool fail_at(const struct row_reader *reader, const char *key, const char *why)
{
    return oracle_fail(reader->run->context, buffer_wrapped(reader->run->context->arena, "", reader->where, key), text_of(why));
}

static bool require_text(const struct row_reader *reader, const char *key, const char *shown)
{
    const struct json_value *value = json_get_literal(reader->row, key);
    return (value->kind == JSON_STRING && value->string.length > 0) || fail_at(reader, shown, "must be a non-empty string");
}

static bool is_name(const struct row_reader *reader, const char *key)
{
    return regex_fullmatch(&reader->run->patterns.name, json_get_literal(reader->row, key)->string);
}

static struct text place(struct arena *arena, const char *what, size_t index)
{
    struct buffer where;
    buffer_start(&where, arena);
    buffer_add_string(&where, what);
    buffer_add_unsigned(&where, index);
    return buffer_text(&where);
}

static bool row_kind(struct row_reader *reader)
{
    const struct json_value *kind = json_get_literal(reader->row, "kind");
    if (kind != NULL && !pyvalue_hashable(judge_access(reader->run->context), kind)) {
        return false;
    }
    for (size_t i = 0; i < ROW_KIND_COUNT; i++) {
        struct name_list keys = {row_keys[i], i == ROUND_FIELD ? ROW_COMMON_KEYS + 2 : ROW_COMMON_KEYS + 1};
        if (json_is_string(kind, kind_names[i]) && reader->row->count == keys.count && pycheck_exact_keys(reader->row, keys)) {
            reader->kind = (enum row_kind)i;
            return true;
        }
    }
    return fail_at(reader, "", "needs exactly id, kind (drop-field, drop-fx, round-field), decision, reason and the keys of its kind");
}

static void add_name(struct row_reader *reader, struct text name)
{
    reader->names[reader->kind][reader->counts[reader->kind]++] = name;
}

static bool row_port(struct row_reader *reader)
{
    const struct json_value *port = json_get_literal(reader->row, "port");
    for (size_t i = 0; i < ORACLE_PORT_COUNT; i++) {
        if (json_is_string(port, oracle_ports[i])) {
            reader->run->table.dropped_ports[i] = true;
            add_name(reader, port->string);
            return true;
        }
    }
    return fail_at(reader, "",
                   "port must be one of ['opener.open', 'store.save', 'store.load', 'audit.append', 'codes.role_of', 'coils.read', "
                   "'volume.free_mb', 'sync.note']");
}

static bool row_field(struct row_reader *reader)
{
    struct oracle_table *table = &reader->run->table;
    if (!require_text(reader, "field", " field")) {
        return false;
    }
    struct text field = json_get_literal(reader->row, "field")->string;
    if (reader->kind == ROUND_FIELD) {
        const struct json_value *multiple = json_get_literal(reader->row, "to");
        if (!is_small(multiple, 2)) {
            return fail_at(reader, "", "to must be an integer of at least 2");
        }
        table->rounds[table->round_count++] = (struct oracle_round){field, multiple->integer};
    }
    add_name(reader, field);
    return true;
}

static bool read_row(struct row_reader *reader)
{
    if (!row_kind(reader) || !require_text(reader, "id", " id") || !require_text(reader, "decision", " decision") ||
        !require_text(reader, "reason", " reason")) {
        return false;
    }
    if (!is_name(reader, "id") || !is_name(reader, "decision")) {
        return fail_at(reader, "", "odd id or decision");
    }
    json_append(reader->run->context->arena, reader->run->table.idents, json_get_literal(reader->row, "id"));
    return reader->kind == DROP_EFFECT ? row_port(reader) : row_field(reader);
}

static int compare_rounds(const void *left, const void *right)
{
    return text_compare(((const struct oracle_round *)left)->field, ((const struct oracle_round *)right)->field);
}

static bool check_distinct(struct row_reader *reader)
{
    struct arena *arena = reader->run->context->arena;
    struct oracle_table *table = &reader->run->table;
    struct text *idents = arena_allocate(arena, (table->idents->count + 1) * sizeof *idents);
    struct text_set distinct;
    for (size_t i = 0; i < table->idents->count; i++) {
        idents[i] = table->idents->items[i]->string;
    }
    if (!text_set_build(arena, idents, table->idents->count, &distinct)) {
        return fail(reader->run, "normalise", "row ids must be distinct");
    }
    bool unique = text_set_build(arena, reader->names[DROP_EFFECT], reader->counts[DROP_EFFECT], &distinct);
    unique = text_set_build(arena, reader->names[ROUND_FIELD], reader->counts[ROUND_FIELD], &distinct) && unique;
    unique = text_set_build(arena, reader->names[DROP_FIELD], reader->counts[DROP_FIELD], &table->dropped) && unique;
    if (table->round_count > 1) {
        qsort(table->rounds, table->round_count, sizeof *table->rounds, compare_rounds);
    }
    return unique || fail(reader->run, "normalise", "two rows for the same field or port");
}

static bool read_rows(struct oracle_run *run, const struct json_value *rows)
{
    struct arena *arena = run->context->arena;
    struct row_reader reader;
    memset(&reader, 0, sizeof reader);
    reader.run = run;
    for (size_t i = 0; i < ROW_KIND_COUNT; i++) {
        reader.names[i] = arena_allocate(arena, (rows->count + 1) * sizeof(struct text));
    }
    run->table.rounds = arena_allocate(arena, (rows->count + 1) * sizeof *run->table.rounds);
    for (size_t i = 0; i < rows->count; i++) {
        reader.row = rows->items[i];
        reader.where = place(arena, "normalise row ", i);
        if (!read_row(&reader)) {
            return false;
        }
    }
    return check_distinct(&reader);
}

static bool listed_rows(const struct json_value *document, const char *key, const struct json_value **rows)
{
    *rows = json_get_literal(document, key);
    return pycheck_only_keys(document, (struct name_list){&key, 1}) && (*rows == NULL || (*rows)->kind == JSON_ARRAY);
}

bool oracle_load_table(struct oracle_run *run, const char *path, size_t extra_frames)
{
    struct json_value *document = NULL;
    const struct json_value *rows = NULL;
    run->table.idents = json_new(run->context->arena, JSON_ARRAY);
    run->table.sha = json_new(run->context->arena, JSON_NULL);
    if (path == NULL) {
        return true;
    }
    if (!load_toml(run, (struct oracle_file){path, extra_frames}, &document, &run->table.sha)) {
        return false;
    }
    if (!listed_rows(document, "row", &rows)) {
        return fail(run, "normalise", "may only contain [[row]] tables");
    }
    return rows == NULL || read_rows(run, rows);
}

static bool bad_trace(const struct row_reader *reader, struct text ident)
{
    struct buffer why;
    buffer_start(&why, reader->run->context->arena);
    buffer_add_string(&why, "bad or repeated trace id ");
    pyrepr_text(&why, ident);
    return oracle_fail(reader->run->context, reader->where, buffer_text(&why));
}

static bool read_exclusion(struct row_reader *reader, struct json_value *seen)
{
    struct name_list keys = {excluded_keys, sizeof excluded_keys / sizeof excluded_keys[0]};
    if (reader->row->count != keys.count || !pycheck_exact_keys(reader->row, keys)) {
        return fail_at(reader, "", "needs exactly trace_id, reason and decision");
    }
    if (!require_text(reader, "trace_id", " trace_id")) {
        return false;
    }
    struct text ident = json_get_literal(reader->row, "trace_id")->string;
    if (!regex_fullmatch(&reader->run->patterns.trace, ident) || json_get(seen, ident) != NULL) {
        return bad_trace(reader, ident);
    }
    if (!require_text(reader, "reason", " reason") || !require_text(reader, "decision", " decision")) {
        return false;
    }
    json_put(reader->run->context->arena, seen, ident, json_get_literal(reader->row, "trace_id"));
    return is_name(reader, "decision") || fail_at(reader, "", "odd decision id");
}

static bool read_exclusions(struct oracle_run *run, const struct json_value *rows)
{
    struct arena *arena = run->context->arena;
    struct json_value *seen = json_new(arena, JSON_OBJECT);
    struct text *idents = arena_allocate(arena, (rows->count + 1) * sizeof *idents);
    struct row_reader reader;
    memset(&reader, 0, sizeof reader);
    reader.run = run;
    for (size_t i = 0; i < rows->count; i++) {
        reader.row = rows->items[i];
        reader.where = place(arena, "exclude entry ", i);
        if (!read_exclusion(&reader, seen)) {
            return false;
        }
        idents[i] = seen->members[i].key;
    }
    text_set_build(arena, idents, rows->count, &run->excluded.traces);
    return true;
}

bool oracle_load_excluded(struct oracle_run *run, const char *path, size_t extra_frames)
{
    struct json_value *document = NULL;
    const struct json_value *rows = NULL;
    run->excluded.sha = json_new(run->context->arena, JSON_NULL);
    if (path == NULL) {
        return true;
    }
    if (!load_toml(run, (struct oracle_file){path, extra_frames}, &document, &run->excluded.sha)) {
        return false;
    }
    if (!listed_rows(document, "exclude", &rows)) {
        return fail(run, "excluded", "may only contain [[exclude]] tables");
    }
    return rows == NULL || read_exclusions(run, rows);
}
