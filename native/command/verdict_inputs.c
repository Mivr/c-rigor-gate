#include "verdict_inputs.h"

#include "pyrepr.h"
#include "text_set.h"
#include "verdict_pins.h"

#include <string.h>

enum input_kind { INPUT_SHA256, INPUT_COMMIT, INPUT_BOOLEAN, INPUT_TIER, INPUT_PRODUCT, INPUT_OPTIONAL_SHA256 };
enum { COMMIT_DIGITS = 40, SHA256_DIGITS = 64 };

struct input_key {
    const char *name;
    enum input_kind kind;
};

static const struct input_key input_keys[] = {
    {"allowed_signers_sha256", INPUT_SHA256},
    {"approvals_sha256", INPUT_OPTIONAL_SHA256},
    {"base", INPUT_COMMIT},
    {"baselines_sha256", INPUT_OPTIONAL_SHA256},
    {"buck2_sha256", INPUT_SHA256},
    {"buckconfig_sha256", INPUT_SHA256},
    {"check_classes_sha256", INPUT_SHA256},
    {"expected_tests_previous_sha256", INPUT_OPTIONAL_SHA256},
    {"expected_tests_sha256", INPUT_SHA256},
    {"fuzz_regressions_sha256", INPUT_OPTIONAL_SHA256},
    {"gate_clean", INPUT_BOOLEAN},
    {"gate_sha", INPUT_COMMIT},
    {"head", INPUT_COMMIT},
    {"llvm_sha256", INPUT_SHA256},
    {"merge_base", INPUT_COMMIT},
    {"oracle_excluded_sha256", INPUT_OPTIONAL_SHA256},
    {"oracle_normalise_sha256", INPUT_OPTIONAL_SHA256},
    {"oracle_policy_sha256", INPUT_OPTIONAL_SHA256},
    {"oracle_sha256", INPUT_OPTIONAL_SHA256},
    {"order_sha256", INPUT_SHA256},
    {"perf_sha256", INPUT_OPTIONAL_SHA256},
    {"policy_sha256", INPUT_SHA256},
    {"product", INPUT_PRODUCT},
    {"product_toml_sha256", INPUT_SHA256},
    {"ram_budget_sha256", INPUT_OPTIONAL_SHA256},
    {"sim_regressions_sha256", INPUT_OPTIONAL_SHA256},
    {"sim_salt_id", INPUT_OPTIONAL_SHA256},
    {"sim_seed_digest", INPUT_OPTIONAL_SHA256},
    {"sim_spec_sha256", INPUT_OPTIONAL_SHA256},
    {"sysroot_sha256", INPUT_SHA256},
    {"task_sha256", INPUT_SHA256},
    {"tier", INPUT_TIER},
    {"toolchain_buck_sha256", INPUT_SHA256},
    {"uncached", INPUT_BOOLEAN},
    {"witness_sha256", INPUT_OPTIONAL_SHA256},
    {"worker_image_sha256", INPUT_SHA256},
};
enum { INPUT_KEY_COUNT = sizeof input_keys / sizeof input_keys[0] };

static const struct input_key hash_keys[] = {
    {"architecture_sha256", INPUT_OPTIONAL_SHA256},
    {"decoupling_baseline_sha256", INPUT_OPTIONAL_SHA256},
    {"decoupling_sha256", INPUT_OPTIONAL_SHA256},
};
enum { HASH_KEY_COUNT = sizeof hash_keys / sizeof hash_keys[0] };

const char *const verdict_tiers[] = {"merge", "nightly"};

static bool is_hex(const struct json_value *value, size_t digits)
{
    if (value == NULL || value->kind != JSON_STRING || value->string.length != digits) {
        return false;
    }
    for (size_t i = 0; i < digits; i++) {
        char byte = value->string.bytes[i];
        if (!((byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'f'))) {
            return false;
        }
    }
    return true;
}

static bool is_tier(const struct json_value *value)
{
    return value != NULL && (json_is_string(value, verdict_tiers[0]) || json_is_string(value, verdict_tiers[1]));
}

static bool is_named(const struct json_value *value)
{
    return value != NULL && value->kind == JSON_STRING && value->string.length > 0;
}

static bool fits(enum input_kind kind, const struct json_value *value)
{
    switch (kind) {
    case INPUT_COMMIT:
        return is_hex(value, COMMIT_DIGITS);
    case INPUT_BOOLEAN:
        return value != NULL && (value->kind == JSON_TRUE || value->kind == JSON_FALSE);
    case INPUT_TIER:
        return is_tier(value);
    case INPUT_PRODUCT:
        return is_named(value);
    case INPUT_SHA256:
    case INPUT_OPTIONAL_SHA256:
    default:
        return is_hex(value, SHA256_DIGITS);
    }
}

static bool is_absent(const struct input_key *key, const struct json_value *value)
{
    return key->kind == INPUT_OPTIONAL_SHA256 && (value == NULL || value->kind == JSON_NULL);
}

struct key_table {
    const struct input_key *keys;
    size_t count;
};

static struct key_table table_of(size_t part)
{
    return part == 0 ? (struct key_table){input_keys, INPUT_KEY_COUNT} : (struct key_table){hash_keys, HASH_KEY_COUNT};
}

static size_t parts_of(long long format)
{
    return format >= VERDICT_FORMAT ? 2 : 1;
}

static void add_missing(struct arena *arena, const struct json_value *inputs, struct key_table table, struct json_value *missing)
{
    for (size_t i = 0; i < table.count; i++) {
        const struct input_key *key = &table.keys[i];
        const struct json_value *value = json_get_literal(inputs, key->name);
        if (!is_absent(key, value) && !fits(key->kind, value)) {
            json_append(arena, missing, json_literal(arena, key->name));
        }
    }
}

static struct key_table kind_only(struct arena *arena, struct key_table table, bool optional)
{
    struct input_key *chosen = arena_allocate(arena, (table.count + 1) * sizeof *chosen);
    size_t count = 0;
    for (size_t i = 0; i < table.count; i++) {
        if ((table.keys[i].kind == INPUT_OPTIONAL_SHA256) == optional) {
            chosen[count++] = table.keys[i];
        }
    }
    return (struct key_table){chosen, count};
}

struct json_value *verdict_inputs_missing(struct arena *arena, const struct json_value *inputs, long long format)
{
    struct json_value *missing = json_new(arena, JSON_ARRAY);
    for (size_t optional = 0; optional < 2; optional++) {
        for (size_t part = 0; part < parts_of(format); part++) {
            add_missing(arena, inputs, kind_only(arena, table_of(part), optional == 1), missing);
        }
    }
    return missing;
}

static struct text_set known_keys(struct arena *arena, long long format)
{
    const char *names[INPUT_KEY_COUNT + HASH_KEY_COUNT];
    size_t count = 0;
    for (size_t part = 0; part < parts_of(format); part++) {
        struct key_table table = table_of(part);
        for (size_t i = 0; i < table.count; i++) {
            names[count++] = table.keys[i].name;
        }
    }
    return text_set_of_literals(arena, names, count);
}


static struct text_set keys_of(struct arena *arena, const struct json_value *object)
{
    struct text *names = arena_allocate(arena, (object->count + 1) * sizeof *names);
    for (size_t i = 0; i < object->count; i++) {
        names[i] = object->members[i].key;
    }
    struct text_set set;
    text_set_build(arena, names, object->count, &set);
    return set;
}

static struct json_value *wrong_keys(struct arena *arena, const struct json_value *inputs, long long format)
{
    struct text_set known = known_keys(arena, format);
    struct text_set given = keys_of(arena, inputs);
    struct text_set absent = text_set_minus(arena, &known, &given);
    struct text_set unknown = text_set_minus(arena, &given, &known);
    struct text_set wrong = text_set_join(arena, &absent, &unknown);
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < wrong.count; i++) {
        json_append(arena, list, json_string(arena, wrong.items[i]));
    }
    return list;
}

bool verdict_inputs_complete(struct arena *arena, const struct json_value *inputs, long long format)
{
    return inputs->kind == JSON_OBJECT && wrong_keys(arena, inputs, format)->count == 0;
}

const struct json_value *verdict_metadata(const struct gate_documents *documents, const char *gate)
{
    for (size_t i = 0; i < documents->order->count; i++) {
        if (documents->items[i] != NULL && text_is(documents->order->items[i], gate)) {
            return json_get_literal(documents->items[i], "metadata");
        }
    }
    return NULL;
}

struct building {
    struct arena *arena;
    struct json_value *inputs;
};

static void put(const struct building *building, const char *key, struct json_value *value)
{
    json_put_literal(building->arena, building->inputs, key, value != NULL ? value : json_new(building->arena, JSON_NULL));
}

static void put_commit(const struct building *building, const struct json_value *clone, const char *key)
{
    struct json_value *value = json_get_literal(clone, key);
    put(building, key, is_hex(value, COMMIT_DIGITS) ? value : NULL);
}

static struct json_value *worker_image(struct arena *arena, const struct json_value *assemble)
{
    static const char prefix[] = "sha256:";
    const struct json_value *image = json_get_literal(assemble, "worker_image");
    if (image == NULL || image->kind != JSON_STRING || !text_starts_with(image->string, text_of(prefix))) {
        return NULL;
    }
    return json_string(arena, (struct text){image->string.bytes + strlen(prefix), image->string.length - strlen(prefix)});
}

static void put_facts(const struct building *building, const struct verdict_facts *facts)
{
    struct arena *arena = building->arena;
    put(building, "gate_sha", json_string(arena, facts->gate_commit));
    put(building, "gate_clean", json_boolean(arena, facts->gate_clean));
    put(building, "product", json_string(arena, facts->product));
    put(building, "uncached", json_boolean(arena, facts->uncached));
    put(building, "tier", json_string(arena, facts->tier.length > 0 ? facts->tier : text_of("nightly")));
}

static void put_pins(const struct building *building, const struct verdict_pins *pins)
{
    put(building, "buckconfig_sha256", pins->buckconfig);
    put(building, "toolchain_buck_sha256", pins->toolchain_buck);
    put(building, "llvm_sha256", pins->llvm);
    put(building, "sysroot_sha256", pins->sysroot);
    put(building, "buck2_sha256", pins->buck2);
}

static bool refuse_incomplete(struct pyaccess access, const struct json_value *inputs)
{
    const struct json_value *wrong = wrong_keys(access.arena, inputs, VERDICT_FORMAT);
    if (wrong->count == 0) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "verdict inputs are incomplete: ");
    pyrepr_value(&message, wrong);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static void put_hashes(const struct building *building, const struct json_value *hashes)
{
    for (size_t i = 0; i < hashes->count; i++) {
        if (json_get(building->inputs, hashes->members[i].key) == NULL) {
            json_put(building->arena, building->inputs, hashes->members[i].key, hashes->members[i].value);
        }
    }
}

bool verdict_inputs_build(struct pyaccess access, const struct verdict_facts *facts, const struct gate_documents *documents,
                          struct json_value **inputs)
{
    const struct json_value *clone = verdict_metadata(documents, "clone");
    const struct json_value *assemble = verdict_metadata(documents, "assemble");
    struct verdict_pins pins;
    if (!verdict_pins_read(access, facts->tree, json_get_literal(assemble, "manifest"), &pins)) {
        return false;
    }
    struct building building = {access.arena, json_new(access.arena, JSON_OBJECT)};
    put_facts(&building, facts);
    put_commit(&building, clone, "head");
    put_commit(&building, clone, "base");
    put_commit(&building, clone, "merge_base");
    put(&building, "sim_seed_digest", json_get_literal(verdict_metadata(documents, "sim"), "seed_digest"));
    put_pins(&building, &pins);
    put(&building, "worker_image_sha256", worker_image(access.arena, assemble));
    put_hashes(&building, facts->hashes);
    *inputs = building.inputs;
    return refuse_incomplete(access, *inputs);
}
