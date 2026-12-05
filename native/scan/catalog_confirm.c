#include "catalog_confirm.h"

#include "arguments.h"
#include "file_io.h"
#include "json_read.h"
#include "pytext.h"
#include "sha256.h"
#include "tool.h"

#include <string.h>

enum confirm_option { SCAN, INPUT, OUTPUT, OPTION_COUNT };

enum { SCAN_SCHEMA = 2 };

static const struct option option_table[OPTION_COUNT] = {
    [SCAN] = {"--scan", 1, true, {NULL, 0, 0}},
    [INPUT] = {"--in", 1, true, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
};

struct text confirm_string(struct confirm *confirm, const struct json_value *object, const char *key)
{
    const struct json_value *value = object == NULL ? NULL : json_get_literal(object, key);
    if (value == NULL || value->kind != JSON_STRING || value->string.length == 0) {
        confirm->broken = true;
        return text_of("broken");
    }
    return value->string;
}

long long confirm_integer(struct confirm *confirm, const struct json_value *object, const char *key)
{
    const struct json_value *value = object == NULL ? NULL : json_get_literal(object, key);
    if (value == NULL || !json_is_integer(value) || value->integer < 0) {
        confirm->broken = true;
        return 0;
    }
    return value->integer;
}

const struct json_value *confirm_array(struct confirm *confirm, const struct json_value *object, const char *key)
{
    const struct json_value *value = object == NULL ? NULL : json_get_literal(object, key);
    if (value == NULL || value->kind != JSON_ARRAY) {
        confirm->broken = true;
        return NULL;
    }
    return value;
}

void confirm_assert(struct confirm *confirm, struct text expression, const char *what, struct text name)
{
    buffer_add_string(&confirm->out, "_Static_assert(");
    buffer_add_text(&confirm->out, expression);
    buffer_add_string(&confirm->out, ", \"catalog: ");
    buffer_add_string(&confirm->out, what);
    buffer_add_byte(&confirm->out, ' ');
    buffer_add_text(&confirm->out, name);
    buffer_add_string(&confirm->out, "\");\n");
}

static void assert_shape(struct confirm *confirm, struct text type, struct text name, const struct json_value *layout)
{
    struct buffer check;
    const char *const keys[] = {"fixed_size", "alignment"};
    const char *const forms[] = {"sizeof(", "_Alignof("};
    const char *const whats[] = {"size", "alignment"};
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        buffer_start(&check, confirm->arena);
        buffer_add_string(&check, forms[i]);
        buffer_add_text(&check, type);
        buffer_add_string(&check, ") == ");
        buffer_add_unsigned(&check, (unsigned long long)confirm_integer(confirm, layout, keys[i]));
        confirm_assert(confirm, buffer_text(&check), whats[i], name);
    }
}

static struct text confirm_record(struct confirm *confirm, struct text name, const struct json_value *tail)
{
    const struct json_value *record = json_get_literal(tail, "record");
    if (record == NULL || record->kind == JSON_NULL) {
        return (struct text){NULL, 0};
    }
    struct text type = confirm_string(confirm, record, "type");
    struct json_value *shape = json_new(confirm->arena, JSON_OBJECT);
    json_put_literal(confirm->arena, shape, "fixed_size", json_get_literal(record, "size"));
    json_put_literal(confirm->arena, shape, "alignment", json_get_literal(record, "alignment"));
    struct text owner = text_concat(confirm->arena, name, text_of(" record"));
    assert_shape(confirm, type, owner, shape);
    confirm_fields(confirm, (struct confirm_layout){type, owner}, confirm_array(confirm, record, "fields"));
    return type;
}

void confirm_entry(struct confirm *confirm, const struct json_value *entry)
{
    struct text type = confirm_string(confirm, entry, "layout_type");
    struct text name = confirm_string(confirm, entry, "name");
    assert_shape(confirm, type, name, entry);
    confirm_fields(confirm, (struct confirm_layout){type, name}, confirm_array(confirm, entry, "fields"));
    const struct json_value *tail = entry == NULL ? NULL : json_get_literal(entry, "tail");
    if (tail == NULL) {
        confirm->broken = true;
        return;
    }
    if (tail->kind != JSON_NULL) {
        confirm_tail(confirm, (struct confirm_layout){type, name}, tail, confirm_record(confirm, name, tail));
    }
}

static bool is_whole(const struct json_value *scan, struct text source_sha256)
{
    const struct json_value *findings = json_get_literal(scan, "findings");
    const struct json_value *digest = json_get_literal(scan, "source_sha256");
    const struct json_value *head = json_get_literal(scan, "head");
    return json_number_equals(json_get_literal(scan, "schema"), SCAN_SCHEMA) && findings != NULL && findings->kind == JSON_ARRAY &&
           findings->count == 0 && head != NULL && head->kind == JSON_STRING && digest != NULL && digest->kind == JSON_STRING &&
           text_equal(digest->string, source_sha256);
}

static void confirm_rows(struct confirm *confirm, const struct json_value *scan)
{
    struct buffer check;
    struct text descriptor = confirm_string(confirm, scan, "descriptor");
    buffer_start(&check, confirm->arena);
    buffer_add_string(&check, "sizeof(");
    buffer_add_text(&check, descriptor);
    buffer_add_string(&check, ") / sizeof((");
    buffer_add_text(&check, descriptor);
    buffer_add_string(&check, ")[0]) == ");
    buffer_add_unsigned(&check, (unsigned long long)confirm_integer(confirm, scan, "length"));
    confirm_assert(confirm, text_of("__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__"), "byte", text_of("order"));
    confirm_assert(confirm, buffer_text(&check), "rows", descriptor);
}

bool confirm_text(struct work work, const struct json_value *scan, struct text source, struct text *checked)
{
    struct confirm confirm = {.arena = work.arena, .broken = false};
    if (!is_whole(scan, sha256_text(work.arena, source))) {
        return work_fail_literal(work, "ScanError", "catalog_confirm: the scan has findings, or is not the scan of this source");
    }
    buffer_start(&confirm.out, work.arena);
    buffer_add_text(&confirm.out, source);
    buffer_add_string(&confirm.out, "\n");
    confirm_rows(&confirm, scan);
    const struct json_value *entries = confirm_array(&confirm, scan, "entries");
    for (size_t i = 0; entries != NULL && i < entries->count; i++) {
        confirm_entry(&confirm, entries->items[i]);
    }
    if (confirm.broken) {
        return work_fail_literal(work, "ScanError", "catalog_confirm: not a catalog scan");
    }
    *checked = buffer_text(&confirm.out);
    return true;
}

static bool confirm_file(struct work work, const struct option *options)
{
    struct text scan_bytes;
    struct text source;
    struct text checked;
    struct json_value *scan = NULL;
    return file_read(work.arena, option_string(&options[SCAN]), &scan_bytes, work.failure) &&
           json_parse(work.arena, scan_bytes, &scan, work.failure) && file_read(work.arena, option_string(&options[INPUT]), &source, work.failure) &&
           confirm_text(work, scan, source, &checked) && tool_write_output(work, option_string(&options[OUTPUT]), checked);
}

enum tool_exit catalog_confirm_main(struct work work, int argument_count, char **arguments)
{
    struct option *options = arena_allocate(work.arena, sizeof option_table);
    memcpy(options, option_table, sizeof option_table);
    struct argument_parser parser = {"catalog_confirm", options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool done = arguments_parse(work, &parser, argument_count, arguments) && confirm_file(work, options);
    return done ? TOOL_DONE : tool_report(work.failure);
}
