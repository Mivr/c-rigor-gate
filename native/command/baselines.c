#include "baselines.h"

#include "pycheck.h"
#include "pyrepr.h"
#include "pyvalue.h"
#include "toml_document.h"
#include "utf8.h"

#include <stdlib.h>

enum { SHA256_DIGITS = 64, DELETE = 0x7F };

struct baseline_rule {
    const char *check;
    const char *rule;
    const char *path;
    const char *symbol;
    const char *measure;
};

const char baselines_directory[] = "baselines";
const char baselines_suffix[] = ".toml";
const char baselines_versions_suffix[] = ".versions";
const char baselines_approval_kind[] = "ratchet";
const char baselines_rule[] = "baselined";
const char baselines_gate_status[] = "BASELINED";

static const char *const checks[] = {"layering", "structure", "symbols"};
static const struct baseline_rule rules[] = {
    {"structure", "function-length", "module", "function", "value"},
    {"structure", "statement-count", "module", "function", "value"},
    {"structure", "parameter-count", "module", "function", "value"},
    {"structure", "nesting-depth", "module", "function", "value"},
    {"structure", "cyclomatic-complexity", "module", "function", "value"},
    {"structure", "file-length", "module", "file", "value"},
    {"structure", "line-length", "module", "file", "value"},
    {"structure", "magic-literal", "module", "file", NULL},
    {"layering", "undeclared-edge", "target", "dep", NULL},
    {"layering", "upward-edge", "target", "dep", NULL},
    {"layering", "edge-kind-violation", "target", "dep", NULL},
    {"layering", "os-header-outside-adapter", "target", "header", NULL},
    {"symbols", "denied-symbol", "target", "symbol", NULL},
    {"symbols", "undeclared-symbol", "target", "symbol", NULL},
    {"symbols", "symbol-collision", "target", "symbol", NULL},
    {"symbols", "weak-symbol", "target", "symbol", NULL},
    {"symbols", "unexpected-export", "target", "symbol", NULL},
    {"symbols", "mutable-global-export", "target", "symbol", NULL},
    {"symbols", "mutable-data", "target", "symbol", NULL},
    {"symbols", "third-party-lifetime-call", "target", "symbol", NULL},
    {"symbols", "third-party-pointer-stored", "target", "symbol", NULL},
    {"symbols", "test-only-dep", "target", "dep", NULL},
    {"symbols", "module-imports-outside-allowlist", "target", "symbol", NULL},
    {"symbols", "module-has-state", "target", "symbol", NULL},
    {"symbols", "library-has-state", "target", "symbol", NULL},
    {"symbols", "module-called-directly", "target", "symbol", NULL},
    {"symbols", "driver-reached-from-module", "target", "dep", NULL},
    {"symbols", "host-only-reached", "target", "dep", NULL},
    {"symbols", "sim-only-reached", "target", "dep", NULL},
    {"symbols", "system-reaches-other-system", "target", "dep", NULL},
    {"symbols", "generic-module-reaches-outside", "target", "dep", NULL}};

struct parsing {
    struct pyaccess access;
    const struct baseline_source *source;
    struct baseline *baseline;
};

bool baselines_is_check(struct text check)
{
    for (size_t i = 0; i < sizeof checks / sizeof checks[0]; i++) {
        if (text_is(check, checks[i])) {
            return true;
        }
    }
    return false;
}

bool baselines_require_check(struct pyaccess access, struct text check)
{
    if (baselines_is_check(check)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "baselines: ");
    pyrepr_text(&message, check);
    buffer_add_string(&message, " is not a check that can be baselined (");
    for (size_t i = 0; i < sizeof checks / sizeof checks[0]; i++) {
        buffer_add_string(&message, i == 0 ? "" : ", ");
        buffer_add_string(&message, checks[i]);
    }
    buffer_add_byte(&message, ')');
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static const struct baseline_rule *rule_named(struct text check, const struct json_value *name)
{
    for (size_t i = 0; name != NULL && i < sizeof rules / sizeof rules[0]; i++) {
        if (text_is(check, rules[i].check) && json_is_string(name, rules[i].rule)) {
            return &rules[i];
        }
    }
    return NULL;
}

static bool is_part(struct text value)
{
    size_t length = 1;
    for (size_t offset = 0; offset < value.length; offset += length) {
        unsigned long code_point = utf8_decode(value, offset, &length);
        if (code_point < ' ' || code_point == DELETE || utf8_is_python_space(code_point)) {
            return false;
        }
    }
    return value.length > 0;
}

static int compare_keys(const struct baseline_key *first, const struct baseline_key *second)
{
    int order = text_compare(first->rule, second->rule);
    order = order != 0 ? order : text_compare(first->path, second->path);
    return order != 0 ? order : text_compare(first->symbol, second->symbol);
}

static int compare_entries(const void *left, const void *right)
{
    return compare_keys(&((const struct baseline_entry *)left)->key, &((const struct baseline_entry *)right)->key);
}

const struct baseline_entry *baselines_find(const struct baseline *baseline, const struct baseline_key *key)
{
    struct baseline_entry wanted = {*key, NULL, false};
    return baseline->count == 0 ? NULL : bsearch(&wanted, baseline->items, baseline->count, sizeof wanted, compare_entries);
}

static void start_message(const struct parsing *parsing, struct buffer *message, const char *before)
{
    buffer_start(message, parsing->access.arena);
    buffer_add_text(message, parsing->source->where);
    buffer_add_string(message, before);
}

static bool refuse(const struct parsing *parsing, const struct buffer *message)
{
    return pyaccess_raise(parsing->access, "InternalError", buffer_text(message));
}

static bool refuse_rule(const struct parsing *parsing, struct text rule)
{
    struct buffer message;
    start_message(parsing, &message, ": rule ");
    pyrepr_text(&message, rule);
    buffer_add_string(&message, " of check ");
    buffer_add_text(&message, parsing->source->check);
    buffer_add_string(&message, " cannot be baselined");
    return refuse(parsing, &message);
}

static bool refuse_table(const struct parsing *parsing, struct text rule)
{
    struct buffer message;
    start_message(parsing, &message, ": [");
    buffer_add_text(&message, rule);
    buffer_add_string(&message, "] must hold [");
    buffer_add_text(&message, rule);
    buffer_add_string(&message, ".\"<path>\"] tables");
    return refuse(parsing, &message);
}

static void add_table_name(struct buffer *message, struct text rule, struct text path)
{
    buffer_add_text(message, rule);
    buffer_add_byte(message, '.');
    buffer_add_text(message, path);
    buffer_add_byte(message, ']');
}

static bool refuse_path(const struct parsing *parsing, struct text rule, struct text path)
{
    struct buffer message;
    start_message(parsing, &message, ": [");
    add_table_name(&message, rule, path);
    buffer_add_string(&message, " must be a non-empty table of symbol = measure");
    return refuse(parsing, &message);
}

static bool refuse_entry(const struct parsing *parsing, const struct baseline_key *key)
{
    struct buffer message;
    start_message(parsing, &message, ": [");
    add_table_name(&message, key->rule, key->path);
    buffer_add_byte(&message, ' ');
    pyrepr_text(&message, key->symbol);
    buffer_add_string(&message, " must be a symbol = a measure (an integer >= 0)");
    return refuse(parsing, &message);
}

static bool take_symbols(const struct parsing *parsing, const struct baseline_rule *row, struct text rule, const struct json_member *path)
{
    if (!is_part(path->key) || path->value->kind != JSON_OBJECT || path->value->count == 0) {
        return refuse_path(parsing, rule, path->key);
    }
    struct baseline *baseline = parsing->baseline;
    for (size_t i = 0; i < path->value->count; i++) {
        const struct json_member *symbol = &path->value->members[i];
        struct baseline_entry entry = {{rule, path->key, symbol->key}, symbol->value, row->measure == NULL};
        if (!is_part(symbol->key) || !json_is_natural(symbol->value)) {
            return refuse_entry(parsing, &entry.key);
        }
        baseline->items[baseline->count++] = entry;
    }
    return true;
}

static size_t symbol_count(const struct json_value *document)
{
    size_t count = 0;
    for (size_t i = 0; i < document->count; i++) {
        const struct json_value *table = document->members[i].value;
        for (size_t j = 0; table->kind == JSON_OBJECT && j < table->count; j++) {
            count += table->members[j].value->count;
        }
    }
    return count;
}

static bool take_rule(const struct parsing *parsing, const struct json_member *rule)
{
    const struct baseline_rule *row = rule_named(parsing->source->check, json_string(parsing->access.arena, rule->key));
    if (row == NULL) {
        return refuse_rule(parsing, rule->key);
    }
    if (rule->value->kind != JSON_OBJECT) {
        return refuse_table(parsing, rule->key);
    }
    for (size_t i = 0; i < rule->value->count; i++) {
        if (!take_symbols(parsing, row, rule->key, &rule->value->members[i])) {
            return false;
        }
    }
    return true;
}

bool baselines_parse(struct pyaccess access, const struct baseline_source *source, struct baseline *baseline)
{
    enum { PARSE_FRAMES = 1 };
    struct parsing parsing = {access, source, baseline};
    struct toml_input input = {source->bytes, PARSE_FRAMES};
    struct json_value *document = NULL;
    if (!baselines_require_check(access, source->check) || !toml_document_parse(access, input, source->where, &document)) {
        return false;
    }
    baseline->items = arena_allocate(access.arena, (symbol_count(document) + 1) * sizeof *baseline->items);
    baseline->count = 0;
    for (size_t i = 0; i < document->count; i++) {
        if (!take_rule(&parsing, &document->members[i])) {
            return false;
        }
    }
    qsort(baseline->items, baseline->count, sizeof *baseline->items, compare_entries);
    return true;
}

static bool take_field(const struct json_value *finding, const char *field, struct text *value)
{
    const struct json_value *found = json_get_literal(finding, field);
    if (found == NULL || found->kind != JSON_STRING || !is_part(found->string)) {
        return false;
    }
    *value = found->string;
    return true;
}

bool baselines_finding_entry(struct pyaccess access, struct text check, const struct json_value *finding, struct baseline_entry *entry)
{
    *entry = (struct baseline_entry){{text_of(""), text_of(""), text_of("")}, NULL, false};
    struct json_value *name = json_get_literal(finding, "rule");
    if (name != NULL && !pyvalue_hashable(access, name)) {
        return false;
    }
    const struct baseline_rule *rule = rule_named(check, name);
    if (rule == NULL || !take_field(finding, rule->path, &entry->key.path) || !take_field(finding, rule->symbol, &entry->key.symbol)) {
        return true;
    }
    entry->key.rule = name->string;
    entry->counted = rule->measure == NULL;
    const struct json_value *measure = entry->counted ? NULL : json_get_literal(finding, rule->measure);
    entry->measure = measure != NULL && json_is_natural(measure) ? measure : NULL;
    return true;
}

struct text baselines_key_text(struct arena *arena, const struct baseline_key *key)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, key->rule);
    buffer_add_byte(&out, ' ');
    buffer_add_text(&out, key->path);
    buffer_add_byte(&out, ' ');
    buffer_add_text(&out, key->symbol);
    return buffer_text(&out);
}

bool baselines_is_sha256(struct text value)
{
    for (size_t i = 0; i < value.length; i++) {
        if (!((value.bytes[i] >= '0' && value.bytes[i] <= '9') || (value.bytes[i] >= 'a' && value.bytes[i] <= 'f'))) {
            return false;
        }
    }
    return value.length == SHA256_DIGITS;
}

struct text baselines_version_scope(struct arena *arena, struct text product, struct text check, struct text digest)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, product);
    buffer_add_byte(&out, ':');
    buffer_add_string(&out, baselines_directory);
    buffer_add_byte(&out, '/');
    buffer_add_text(&out, check);
    buffer_add_string(&out, baselines_suffix);
    buffer_add_string(&out, ":sha256:");
    buffer_add_text(&out, digest);
    return buffer_text(&out);
}
