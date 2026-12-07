#include "oracle.h"

#include "buffer.h"
#include "json_compact.h"
#include "json_read.h"
#include "pyint.h"
#include "pynumeral.h"
#include "pyrepr.h"
#include "pyvalue.h"

#include <string.h>

enum { MAX_TRACE_BYTES = 8 << 20, CFG_KEY_COUNT = 12, PREFIX_KEYS = 3, OP_COUNT = 13, MAX_OP_KEYS = 3 };

static const char *const cfg_keys[CFG_KEY_COUNT] = {"k",         "v",     "id",          "src",         "seed",          "start_ms", "lang",
                                                    "inventory", "codes", "pulse_units", "min_free_mb", "offline_age_ms"};
static const char *const input_prefix[PREFIX_KEYS] = {"k", "t", "op"};
static const char *const effect_prefix[PREFIX_KEYS] = {"k", "t", "port"};

struct op_rule {
    const char *name;
    const char *keys[MAX_OP_KEYS];
};

static const struct op_rule ops[OP_COUNT] = {
    {"digit", {"d", NULL, NULL}},        {"backspace", {NULL, NULL, NULL}},  {"submit", {NULL, NULL, NULL}},
    {"scan", {"text", NULL, NULL}},      {"choose", {"size", NULL, NULL}},   {"cancel", {NULL, NULL, NULL}},
    {"dismiss", {"intent", NULL, NULL}}, {"dismiss_report", {NULL, NULL, NULL}}, {"ack_opened", {NULL, NULL, NULL}},
    {"lang", {"lang", NULL, NULL}},      {"tick", {"adv_ms", NULL, NULL}},   {"set_codes_offline", {NULL, NULL, NULL}},
    {"fail", {"port", "count", "err"}}};

struct trace_reader {
    struct judge_context *context;
    const struct oracle_source *source;
    struct arena scratch;
    size_t offset;
    size_t number;
    struct text line;
    const struct json_value *time;
    struct buffer steps;
    struct buffer effects;
};

static bool fail_line(const struct trace_reader *reader, const char *part, struct text why)
{
    struct buffer where;
    buffer_start(&where, reader->context->arena);
    buffer_add_text(&where, reader->source->where);
    buffer_add_string(&where, " line ");
    buffer_add_unsigned(&where, reader->number);
    buffer_add_string(&where, part);
    return oracle_fail(reader->context, buffer_text(&where), why);
}

static bool next_line(struct trace_reader *reader)
{
    struct text data = reader->source->data;
    if (reader->offset >= data.length) {
        return false;
    }
    const char *start = data.bytes + reader->offset;
    const char *end = memchr(start, '\n', data.length - reader->offset);
    reader->line = (struct text){start, (size_t)(end - start)};
    reader->offset += reader->line.length + 1;
    reader->number++;
    return true;
}

static bool effect_follows(const struct trace_reader *reader)
{
    struct text data = reader->source->data;
    struct text rest = {data.bytes + reader->offset, data.length - reader->offset};
    return text_starts_with(rest, text_of("{\"k\":\"fx\""));
}

static bool parse_json(struct trace_reader *reader, const char *part, struct text text, struct json_value **value)
{
    struct failure inner;
    failure_clear(&inner);
    if (json_parse_hooked(&reader->scratch, text, value, &inner)) {
        return true;
    }
    return fail_line(reader, part, buffer_wrapped(reader->context->arena, "not valid JSON: ", inner.message, ""));
}

static bool raise_copy(struct judge_context *context, const struct failure *inner)
{
    struct text message = {arena_copy(context->arena, inner->message.bytes, inner->message.length), inner->message.length};
    return failure_raise(context->failure, inner->kind, message);
}

static bool read_record(struct trace_reader *reader, struct json_value **record)
{
    struct failure inner;
    struct text compact;
    failure_clear(&inner);
    if (!parse_json(reader, "", reader->line, record)) {
        return false;
    }
    if ((*record)->kind == JSON_OBJECT && !json_compact_bytes(&reader->scratch, *record, &compact, &inner)) {
        return raise_copy(reader->context, &inner);
    }
    return ((*record)->kind == JSON_OBJECT && text_equal(compact, reader->line)) ||
           fail_line(reader, "", text_of("not a compact JSON object"));
}

static bool keys_start(const struct json_value *record, struct name_list names)
{
    bool same = record->count >= names.count;
    for (size_t i = 0; same && i < names.count; i++) {
        same = text_is(record->members[i].key, names.names[i]);
    }
    return same;
}

static void add_names(struct buffer *out, struct name_list names)
{
    struct text *items = arena_allocate(out->arena, (names.count + 1) * sizeof *items);
    for (size_t i = 0; i < names.count; i++) {
        items[i] = text_of(names.names[i]);
    }
    pycheck_texts(out, items, names.count);
}

static bool check_cfg_keys(struct trace_reader *reader, const struct json_value *record)
{
    struct name_list names = {cfg_keys, CFG_KEY_COUNT};
    if (record->count == names.count && keys_start(record, names)) {
        return true;
    }
    struct buffer why;
    buffer_start(&why, reader->context->arena);
    struct text *got = arena_allocate(reader->context->arena, (record->count + 1) * sizeof *got);
    for (size_t i = 0; i < record->count; i++) {
        got[i] = record->members[i].key;
    }
    buffer_add_string(&why, "keys must be ");
    add_names(&why, names);
    buffer_add_string(&why, ", got ");
    pycheck_texts(&why, got, record->count);
    return fail_line(reader, "", buffer_text(&why));
}

static bool check_prefix(struct trace_reader *reader, const struct json_value *record, struct name_list names)
{
    if (keys_start(record, names)) {
        return true;
    }
    struct buffer why;
    buffer_start(&why, reader->context->arena);
    buffer_add_string(&why, "must start with the keys ");
    add_names(&why, names);
    return fail_line(reader, "", buffer_text(&why));
}

static bool read_cfg(struct trace_reader *reader)
{
    struct json_value *record = NULL;
    if (!read_record(reader, &record) || !check_cfg_keys(reader, record)) {
        return false;
    }
    return (json_is_string(record->members[0].value, "cfg") && json_is_string(record->members[1].value, "vm-trace/1")) ||
           fail_line(reader, "", text_of("must be a cfg record of vm-trace/1"));
}

static bool op_fits(const struct json_value *record)
{
    size_t given = record->count - PREFIX_KEYS;
    for (size_t i = 0; i < OP_COUNT; i++) {
        if (json_is_string(record->members[2].value, ops[i].name)) {
            size_t count = 0;
            bool same = true;
            while (count < MAX_OP_KEYS && ops[i].keys[count] != NULL) {
                same = same && count < given && text_is(record->members[PREFIX_KEYS + count].key, ops[i].keys[count]);
                count++;
            }
            return same && count == given;
        }
    }
    return false;
}

static bool odd_input(struct trace_reader *reader, const struct json_value *name)
{
    struct buffer why;
    buffer_start(&why, reader->context->arena);
    buffer_add_string(&why, "not an input record of vm-trace/1 (op ");
    pyrepr_value(&why, name);
    buffer_add_byte(&why, ')');
    return fail_line(reader, "", buffer_text(&why));
}

static bool read_input(struct trace_reader *reader)
{
    struct json_value *record = NULL;
    if (!read_record(reader, &record) || !check_prefix(reader, record, (struct name_list){input_prefix, PREFIX_KEYS})) {
        return false;
    }
    const struct json_value *name = record->members[2].value;
    bool input = json_is_string(record->members[0].value, "in");
    if (input && !pyvalue_hashable(judge_access(reader->context), name)) {
        return false;
    }
    if (!input || !op_fits(record)) {
        return odd_input(reader, name);
    }
    reader->time = record->members[1].value;
    return json_is_natural(reader->time) || fail_line(reader, " t", text_of("must be a non-negative integer"));
}

static bool read_effect(struct trace_reader *reader)
{
    struct json_value *record = NULL;
    struct oracle_effect effect = {reader->line, 0};
    if (!read_record(reader, &record) || !check_prefix(reader, record, (struct name_list){effect_prefix, PREFIX_KEYS})) {
        return false;
    }
    while (effect.port < ORACLE_PORT_COUNT && !json_is_string(record->members[2].value, oracle_ports[effect.port])) {
        effect.port++;
    }
    if (!json_is_string(record->members[0].value, "fx") || effect.port == ORACLE_PORT_COUNT ||
        !pyvalue_equal(record->members[1].value, reader->time)) {
        return fail_line(reader, "", text_of("not an fx record of vm-trace/1 at the time of its input"));
    }
    buffer_add(&reader->effects, (const char *)&effect, sizeof effect);
    return true;
}

static bool split_view(struct text line, struct text *time, struct text *state)
{
    static const char head[] = "{\"k\":\"vw\",\"t\":";
    static const char middle[] = ",\"s\":{";
    size_t start = sizeof head - 1;
    size_t end = start;
    if (!text_starts_with(line, text_of(head))) {
        return false;
    }
    while (end < line.length && line.bytes[end] >= '0' && line.bytes[end] <= '9') {
        end++;
    }
    size_t body = end + sizeof middle - 2;
    if (end == start || !text_starts_with((struct text){line.bytes + end, line.length - end}, text_of(middle)) || line.length < body + 3 ||
        memcmp(line.bytes + line.length - 2, "}}", 2) != 0) {
        return false;
    }
    *time = (struct text){line.bytes + start, end - start};
    *state = (struct text){line.bytes + body, line.length - body - 1};
    return true;
}

static bool read_view(struct trace_reader *reader, struct text *state)
{
    struct text time = pyint_digits(&reader->scratch, reader->time);
    struct text unsettled = buffer_wrapped(&reader->scratch, "{\"k\":\"ns\",\"t\":", time, "}");
    struct text given = text_of("");
    struct text number;
    struct json_value *document = NULL;
    *state = text_of("");
    if (reader->source->allow_unsettled && text_equal(reader->line, unsettled)) {
        return true;
    }
    bool shaped = split_view(reader->line, &given, state);
    if (shaped && !pynumeral_integer(judge_access(reader->context), given, &number)) {
        return false;
    }
    if (!shaped || !text_equal(given, time)) {
        return fail_line(reader, "", text_of("not a vw record at the time of its input"));
    }
    return parse_json(reader, " s", *state, &document);
}

static bool no_view(const struct trace_reader *reader)
{
    struct buffer why;
    buffer_start(&why, reader->context->arena);
    buffer_add_string(&why, "the input at line ");
    buffer_add_unsigned(&why, reader->number);
    buffer_add_string(&why, " has no view");
    return oracle_fail(reader->context, reader->source->where, buffer_text(&why));
}

static bool after_unsettled(const struct trace_reader *reader)
{
    struct buffer why;
    buffer_start(&why, reader->context->arena);
    buffer_add_string(&why, "records after the ns record at line ");
    buffer_add_unsigned(&why, reader->number);
    return oracle_fail(reader->context, reader->source->where, buffer_text(&why));
}

static bool read_effects(struct trace_reader *reader, size_t *count)
{
    *count = 0;
    while (effect_follows(reader)) {
        next_line(reader);
        if (!read_effect(reader)) {
            return false;
        }
        (*count)++;
    }
    return true;
}

static bool read_step(struct trace_reader *reader, struct oracle_step *step)
{
    step->line = reader->number;
    step->input = reader->line;
    if (!read_input(reader) || !read_effects(reader, &step->effect_count)) {
        return false;
    }
    if (!next_line(reader)) {
        reader->number = step->line;
        return no_view(reader);
    }
    step->view = reader->line;
    if (!read_view(reader, &step->state)) {
        return false;
    }
    return step->state.length > 0 || reader->offset == reader->source->data.length || after_unsettled(reader);
}

static bool read_steps(struct trace_reader *reader)
{
    bool valid = true;
    arena_open(&reader->scratch);
    while (valid && next_line(reader)) {
        struct oracle_step step;
        memset(&step, 0, sizeof step);
        valid = read_step(reader, &step);
        arena_clear(&reader->scratch);
        if (valid) {
            buffer_add(&reader->steps, (const char *)&step, sizeof step);
        }
    }
    arena_close(&reader->scratch);
    return valid;
}

static bool check_bytes(struct judge_context *context, const struct oracle_source *source)
{
    struct text data = source->data;
    if (data.length == 0 || data.length > MAX_TRACE_BYTES || data.bytes[data.length - 1] != '\n' ||
        memchr(data.bytes, '\r', data.length) != NULL) {
        return oracle_fail(context, source->where, text_of("must be non-empty LF-terminated text without CR, at most 8388608 bytes"));
    }
    bool empty = data.bytes[0] == '\n';
    for (size_t i = 1; !empty && i < data.length; i++) {
        empty = data.bytes[i] == '\n' && data.bytes[i - 1] == '\n';
    }
    return !empty || oracle_fail(context, source->where, text_of("an empty line"));
}

static void finish(const struct trace_reader *reader, struct oracle_trace *trace)
{
    struct oracle_step *steps = (struct oracle_step *)(void *)reader->steps.bytes;
    const struct oracle_effect *effects = (const struct oracle_effect *)(const void *)reader->effects.bytes;
    trace->step_count = reader->steps.length / sizeof *steps;
    trace->lines = reader->number;
    trace->steps = steps;
    for (size_t i = 0; i < trace->step_count; i++) {
        steps[i].effects = effects;
        effects += steps[i].effect_count;
    }
}

bool oracle_parse_trace(struct judge_context *context, const struct oracle_source *source, struct oracle_trace *trace)
{
    struct trace_reader reader;
    memset(&reader, 0, sizeof reader);
    reader.context = context;
    reader.source = source;
    buffer_start(&reader.steps, context->arena);
    buffer_start(&reader.effects, context->arena);
    buffer_add(&reader.effects, "", 0);
    if (!check_bytes(context, source) || !next_line(&reader)) {
        return false;
    }
    arena_open(&reader.scratch);
    bool valid = read_cfg(&reader);
    arena_close(&reader.scratch);
    if (!valid || !read_steps(&reader)) {
        return false;
    }
    trace->cfg = (struct text){source->data.bytes, 0};
    trace->cfg.length = (size_t)((const char *)memchr(source->data.bytes, '\n', source->data.length) - source->data.bytes);
    finish(&reader, trace);
    return true;
}
