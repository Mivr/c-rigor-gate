#include "verdict_lines.h"

#include "baselines.h"
#include "json_read.h"
#include "json_write.h"
#include "pyrepr.h"
#include "sha256.h"
#include "verdict_inputs.h"

static const char prefix[] = "rigor verify: ";

static bool print_named(struct command *command, const char *name, const struct json_value *value)
{
    struct buffer line;
    command_message(command, &line);
    buffer_add_string(&line, prefix);
    buffer_add_string(&line, name);
    buffer_add_byte(&line, ' ');
    pystr_value(&line, value);
    return command_print(command, &line);
}

static bool print_tier(struct command *command, const struct json_value *inputs)
{
    const struct json_value *tier = json_get_literal(inputs, "tier");
    bool known = tier != NULL && (json_is_string(tier, verdict_tiers[0]) || json_is_string(tier, verdict_tiers[1]));
    return print_named(command, "tier", known ? tier : json_literal(command_arena(command), "unknown"));
}

static bool print_simulation(struct command *command, const struct json_value *inputs)
{
    static const char *const keys[] = {"sim_spec_sha256", "sim_salt_id", "sim_seed_digest"};
    for (size_t i = 0; inputs != NULL && inputs->kind == JSON_OBJECT && i < sizeof keys / sizeof keys[0]; i++) {
        const struct json_value *value = json_get_literal(inputs, keys[i]);
        bool given = value != NULL && json_is_truthy(value);
        if (!print_named(command, keys[i], given ? value : json_literal(command_arena(command), "none"))) {
            return false;
        }
    }
    return true;
}

static bool is_baselined(const struct json_value *entry)
{
    const struct json_value *status = json_get_literal(entry, "status");
    return status != NULL && json_is_string(status, baselines_gate_status);
}

static bool gates_are_readable(const struct json_value *gates)
{
    if (gates == NULL || gates->kind != JSON_ARRAY) {
        return false;
    }
    for (size_t i = 0; i < gates->count; i++) {
        const struct json_value *entry = gates->items[i];
        if (json_get_literal(entry, "status") == NULL || (is_baselined(entry) && json_get_literal(entry, "id") == NULL)) {
            return false;
        }
    }
    return true;
}

static bool print_baselined(struct command *command, const struct json_value *gates)
{
    size_t count = gates_are_readable(gates) ? gates->count : 0;
    for (size_t i = 0; i < count; i++) {
        if (is_baselined(gates->items[i]) && !print_named(command, "BASELINED", json_get_literal(gates->items[i], "id"))) {
            return false;
        }
    }
    return true;
}

bool verdict_lines_print(struct command *command, struct text data)
{
    struct json_value *document = NULL;
    struct failure problem;
    failure_clear(&problem);
    if (!json_parse(command_arena(command), data, &document, &problem) && !failure_is_value_error(&problem)) {
        return failure_raise(command_failure(command), problem.kind, problem.message);
    }
    const struct json_value *core = problem.raised ? NULL : json_get_literal(document, "core");
    const struct json_value *inputs = json_get_literal(core, "inputs");
    return print_tier(command, inputs) && print_simulation(command, inputs) && print_baselined(command, json_get_literal(core, "gates"));
}

bool verdict_lines_accept(struct command *command, struct text data)
{
    struct json_value *document = NULL;
    struct text bytes;
    struct buffer line;
    struct arena *arena = command_arena(command);
    struct failure *failure = command_failure(command);
    if (!json_parse(arena, data, &document, failure) ||
        !json_canonical_bytes(arena, json_get_literal(document, "core"), &bytes, failure)) {
        return false;
    }
    command_message(command, &line);
    buffer_add_string(&line, prefix);
    buffer_add_string(&line, "OK (signed PASS, core_sha256 ");
    sha256_hex(&line, bytes);
    buffer_add_byte(&line, ')');
    return command_print(command, &line);
}
