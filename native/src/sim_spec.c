#include "sim.h"

#include "buffer.h"
#include "file_io.h"
#include "grade_policy.h"
#include "sha256.h"

#include <string.h>

enum { SPEC_TABLE_COUNT = 4, SEED_INPUT_BYTES = 128, INDEX_BYTES = 8 };

static const char *const spec_keys[] = {"invariants", "faults", "screens", "zero_counters", "coverage", "workload", "fault", "constants"};
static const char *const spec_tables[] = {"spec [coverage]", "spec [workload]", "spec [fault]", "spec [constants]"};

static bool spec_document(struct sim_run *run, const char *path, size_t extra_frames, struct json_value **document)
{
    struct toml_input input = {{"", 0}, extra_frames};
    struct toml_wrap wrap = {path, " is not valid TOML: ", false};
    if (!file_read(run->context->arena, path, &input.bytes, run->context->failure) ||
        !grade_policy_toml(run->context, &wrap, input, document)) {
        return false;
    }
    run->spec.sha = json_string(run->context->arena, sha256_text(run->context->arena, input.bytes));
    return true;
}

static bool spec_shape(struct sim_run *run, const struct json_value *document)
{
    struct name_list keys = {spec_keys, sizeof spec_keys / sizeof spec_keys[0]};
    if (!sim_only_keys(run->context, sim_word("spec"), document, keys)) {
        return false;
    }
    for (size_t i = 0; i < SPEC_TABLE_COUNT; i++) {
        const struct json_value *table = json_get_literal(document, spec_keys[SIM_LIST_COUNT + i]);
        if (table != NULL && table->kind != JSON_OBJECT) {
            return sim_fail(run->context, sim_word(spec_tables[i]), sim_word("must be a table"));
        }
    }
    return true;
}

static bool spec_lists(struct sim_run *run, const struct json_value *document)
{
    struct sim_spec *spec = &run->spec;
    for (size_t i = 0; i < SIM_LIST_COUNT; i++) {
        const struct json_value *list = json_get_literal(document, spec_keys[i]);
        if (list != NULL &&
            pycheck_names(run->context->arena, list, &run->patterns.name, &spec->lists[i]) != PYCHECK_NAMES_VALID) {
            struct sim_words where = {"spec ", text_of(spec_keys[i]), ""};
            return sim_fail(run->context, where, sim_word("must be a list of distinct names"));
        }
    }
    const struct json_value *faults = json_get_literal(document, "faults");
    spec->faults = faults != NULL ? faults : spec->faults;
    return true;
}

static bool spec_minimum(struct sim_run *run, const struct json_value *value, const char *where, long long *minimum)
{
    if (value == NULL) {
        return true;
    }
    if (!sim_integer(run->context, sim_word(where), value, 1)) {
        return false;
    }
    *minimum = value->integer;
    return true;
}

static bool spec_values(struct sim_run *run, const struct json_value *document)
{
    static const char *const coverage_keys[] = {"min_checked", "min_fired"};
    const struct json_value *coverage = json_get_literal(document, "coverage");
    if (coverage != NULL && !sim_only_keys(run->context, sim_word("spec [coverage]"), coverage, (struct name_list){coverage_keys, 2})) {
        return false;
    }
    return spec_lists(run, document) &&
           spec_minimum(run, json_get_literal(coverage, "min_checked"), "spec min_checked", &run->spec.min_checked) &&
           spec_minimum(run, json_get_literal(coverage, "min_fired"), "spec min_fired", &run->spec.min_fired);
}

bool sim_load_spec(struct sim_run *run, const char *path, size_t extra_frames)
{
    struct json_value *document = NULL;
    memset(&run->spec, 0, sizeof run->spec);
    run->spec.faults = json_new(run->context->arena, JSON_ARRAY);
    run->spec.sha = json_new(run->context->arena, JSON_NULL);
    run->spec.min_checked = 1;
    run->spec.min_fired = 1;
    return path == NULL || (spec_document(run, path, extra_frames, &document) && spec_shape(run, document) && spec_values(run, document));
}

static bool require_ascii(struct judge_context *context, const char *path, struct text data)
{
    size_t position = 0;
    while (position < data.length && (unsigned char)data.bytes[position] < 0x80) {
        position++;
    }
    if (position == data.length) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, path);
    buffer_add_string(&message, " is not ASCII: 'ascii' codec can't decode byte 0x");
    buffer_add_hex(&message, (unsigned char)data.bytes[position], 2);
    buffer_add_string(&message, " in position ");
    buffer_add_unsigned(&message, position);
    buffer_add_string(&message, ": ordinal not in range(128)");
    return judge_internal_error(context, buffer_text(&message));
}

static unsigned char hex_byte(const char *digits)
{
    unsigned high = digits[0] <= '9' ? (unsigned)(digits[0] - '0') : (unsigned)(digits[0] - 'a' + 10);
    unsigned low = digits[1] <= '9' ? (unsigned)(digits[1] - '0') : (unsigned)(digits[1] - 'a' + 10);
    return (unsigned char)(high * 16 + low);
}

void sim_hex_bytes(struct text digits, unsigned char *bytes)
{
    for (size_t i = 0; i + 1 < digits.length; i += 2) {
        bytes[i / 2] = hex_byte(digits.bytes + i);
    }
}

bool sim_load_salt(struct sim_run *run, const char *path)
{
    struct text data = text_of("");
    if (path != NULL && (!file_read(run->context->arena, path, &data, run->context->failure) || !require_ascii(run->context, path, data))) {
        return false;
    }
    data.length -= data.length > 0 && data.bytes[data.length - 1] == '\n' ? 1 : 0;
    if (data.length > 2 * SIM_SALT_BYTES || data.length % 2 != 0 || !sim_hex_digits(data, data.length)) {
        return sim_fail(run->context, sim_word(path), sim_word("a salt is lowercase hex of at most 64 bytes"));
    }
    run->salt.length = data.length / 2;
    sim_hex_bytes(data, run->salt.bytes);
    struct text bytes = {(const char *)run->salt.bytes, run->salt.length};
    run->salt.ident = sha256_text(run->context->arena, bytes);
    return true;
}

struct text sim_seed(struct arena *arena, const struct sim_salt *salt, const unsigned char *world, unsigned long long index)
{
    static const char tag[] = "rigor-sim-v1";
    char input[SEED_INPUT_BYTES];
    size_t length = sizeof tag - 1;
    memcpy(input, tag, length);
    memcpy(input + length, salt->bytes, salt->length);
    length += salt->length;
    memcpy(input + length, world, SIM_SHA_BYTES);
    length += SIM_SHA_BYTES;
    for (size_t i = 0; i < INDEX_BYTES; i++) {
        input[length + i] = (char)(unsigned char)(index >> (8 * i) & 0xFF);
    }
    struct text digest = sha256_text(arena, (struct text){input, length + INDEX_BYTES});
    digest.length = SIM_SEED_DIGITS;
    return digest;
}
