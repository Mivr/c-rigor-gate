#include "verdict.h"

#include "baselines.h"
#include "directory.h"
#include "file_io.h"
#include "files.h"
#include "json_read.h"
#include "json_write.h"
#include "native_text.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "pytext.h"
#include "result.h"
#include "sha256.h"
#include "text_set.h"
#include "utf8.h"
#include "verdict_checks.h"

struct result_file {
    struct pyaccess access;
    const char *path;
    struct text gate;
};

static bool is_gate_id(struct text value)
{
    for (size_t i = 0; i < value.length; i++) {
        char byte = value.bytes[i];
        bool plain = (byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9');
        if (!plain && (i == 0 || (byte != '_' && byte != '.' && byte != '-'))) {
            return false;
        }
    }
    return value.length > 0;
}

bool verdict_parse_order(struct pyaccess access, struct text data, struct gate_order *order)
{
    if (!utf8_require_valid(access.arena, data, access.failure)) {
        return false;
    }
    struct list lines = pytext_split_on(access.arena, data, '\n');
    *order = (struct gate_order){lines.items, lines.count - (list_text(&lines, lines.count - 1).length == 0 ? 1 : 0)};
    for (size_t i = 0; i < order->count; i++) {
        if (!is_gate_id(order->items[i])) {
            struct buffer message;
            buffer_start(&message, access.arena);
            buffer_add_string(&message, "bad gate id in order file: ");
            pyrepr_text(&message, order->items[i]);
            return pyaccess_raise(access, "InternalError", buffer_text(&message));
        }
    }
    struct text_set unique;
    return text_set_build(access.arena, order->items, order->count, &unique) ||
           pyaccess_raise(access, "InternalError", text_of("duplicate gate id in order file"));
}

static void start_message(const struct result_file *file, struct buffer *message, const char *after)
{
    buffer_start(message, file->access.arena);
    buffer_add_text(message, native_text_decode(file->access.arena, file->path));
    buffer_add_string(message, after);
}

static bool refuse_file(const struct result_file *file, const char *after)
{
    struct buffer message;
    start_message(file, &message, after);
    return pyaccess_raise(file->access, "InternalError", buffer_text(&message));
}

static bool refuse_finding(const struct result_file *file, const char *after)
{
    struct buffer message;
    buffer_start(&message, file->access.arena);
    buffer_add_text(&message, file->gate);
    buffer_add_string(&message, after);
    return pyaccess_raise(file->access, "InternalError", buffer_text(&message));
}

static bool refuse_gate(const struct result_file *file, const struct json_value *gate)
{
    struct buffer message;
    start_message(file, &message, " belongs to gate ");
    pyrepr_value(&message, gate);
    buffer_add_string(&message, ", not ");
    pyrepr_text(&message, file->gate);
    return pyaccess_raise(file->access, "InternalError", buffer_text(&message));
}

static bool parse_document(const struct result_file *file, struct text bytes, struct json_value **document)
{
    struct failure problem;
    failure_clear(&problem);
    if (json_parse(file->access.arena, bytes, document, &problem)) {
        return true;
    }
    if (!failure_is_value_error(&problem)) {
        return pyaccess_raise(file->access, problem.kind, problem.message);
    }
    struct buffer message;
    start_message(file, &message, " is not valid JSON: ");
    buffer_add_text(&message, problem.message);
    return pyaccess_raise(file->access, "InternalError", buffer_text(&message));
}

static bool check_shape(const struct result_file *file, const struct json_value *document)
{
    static const char *const keys[] = {"gate", "status", "findings", "metadata"};
    if (document->kind != JSON_OBJECT || !pycheck_exact_keys(document, (struct name_list){keys, 4})) {
        return refuse_file(file, " has the wrong shape");
    }
    const struct json_value *gate = json_get_literal(document, "gate");
    if (gate->kind != JSON_STRING || !text_equal(gate->string, file->gate)) {
        return refuse_gate(file, gate);
    }
    const struct json_value *status = json_get_literal(document, "status");
    if (!json_is_string(status, "PASS") && !json_is_string(status, "FAIL")) {
        return refuse_file(file, " has a bad status");
    }
    return (json_get_literal(document, "findings")->kind == JSON_ARRAY && json_get_literal(document, "metadata")->kind == JSON_OBJECT) ||
           refuse_file(file, " has bad findings or metadata");
}

static bool check_finding(const struct result_file *file, const struct json_value *finding, bool *has_error)
{
    const struct json_value *rule = json_get_literal(finding, "rule");
    const struct json_value *severity = json_get_literal(finding, "severity");
    if (rule == NULL || rule->kind != JSON_STRING) {
        return refuse_finding(file, ": finding without a rule");
    }
    bool is_error = severity != NULL && json_is_string(severity, "error");
    *has_error = *has_error || is_error;
    return is_error || (severity != NULL && json_is_string(severity, "info")) || refuse_finding(file, ": finding with a bad severity");
}

static bool check_findings(const struct result_file *file, const struct json_value *document)
{
    const struct json_value *findings = json_get_literal(document, "findings");
    bool has_error = false;
    for (size_t i = 0; i < findings->count; i++) {
        if (!check_finding(file, findings->items[i], &has_error)) {
            return false;
        }
    }
    return json_is_string(json_get_literal(document, "status"), "FAIL") == has_error ||
           refuse_file(file, ": status disagrees with its findings");
}

static bool load_result(const struct result_file *file, struct json_value **document)
{
    struct text bytes;
    *document = NULL;
    if (!path_lexists(file->path)) {
        return true;
    }
    if (!file_is_regular(file->path)) {
        return refuse_file(file, " is not a regular file");
    }
    return file_read(file->access.arena, file->path, &bytes, file->access.failure) && parse_document(file, bytes, document) &&
           check_shape(file, *document) && check_findings(file, *document);
}

bool verdict_load_results(struct pyaccess access, const char *directory, const struct gate_order *order, struct gate_documents *documents)
{
    *documents = (struct gate_documents){order, arena_allocate(access.arena, (order->count + 1) * sizeof *documents->items)};
    if (!directory_exists(directory)) {
        struct buffer message;
        buffer_start(&message, access.arena);
        buffer_add_string(&message, "results path is not a directory: ");
        buffer_add_text(&message, native_text_decode(access.arena, directory));
        return pyaccess_raise(access, "InternalError", buffer_text(&message));
    }
    for (size_t i = 0; i < order->count; i++) {
        const char *path = files_with_suffix(access.arena, directory_join(access.arena, directory, order->items[i]), ".json");
        struct result_file file = {access, path, order->items[i]};
        if (!load_result(&file, &documents->items[i])) {
            return false;
        }
    }
    return true;
}

static bool findings_digest(struct pyaccess access, const struct json_value *findings, struct json_value **digest)
{
    struct json_value *sorted = NULL;
    struct text bytes;
    if (!result_sort_findings(access.arena, findings, &sorted, access.failure) ||
        !json_canonical_bytes(access.arena, sorted, &bytes, access.failure)) {
        return false;
    }
    struct buffer out;
    buffer_start(&out, access.arena);
    sha256_hex(&out, bytes);
    *digest = json_string(access.arena, buffer_text(&out));
    return true;
}

static bool is_baselined(const struct json_value *findings)
{
    for (size_t i = 0; i < findings->count; i++) {
        if (json_is_string(json_get_literal(findings->items[i], "rule"), baselines_rule)) {
            return true;
        }
    }
    return false;
}

static const char *status_of(const struct json_value *document)
{
    if (document == NULL) {
        return "NOT_RUN";
    }
    if (json_is_string(json_get_literal(document, "status"), "FAIL")) {
        return "FAIL";
    }
    return is_baselined(json_get_literal(document, "findings")) ? baselines_gate_status : "PASS";
}

static bool add_gate(struct pyaccess access, struct text gate, const struct json_value *document, struct json_value *gates)
{
    struct json_value *none = json_new(access.arena, JSON_ARRAY);
    const struct json_value *findings = document == NULL ? none : json_get_literal(document, "findings");
    struct json_value *digest = NULL;
    if (!findings_digest(access, findings, &digest)) {
        return false;
    }
    struct json_value *entry = json_new(access.arena, JSON_OBJECT);
    json_put_literal(access.arena, entry, "id", json_string(access.arena, gate));
    json_put_literal(access.arena, entry, "status", json_literal(access.arena, status_of(document)));
    json_put_literal(access.arena, entry, "findings_count", json_integer(access.arena, (long long)findings->count));
    json_put_literal(access.arena, entry, "findings_sha256", digest);
    json_append(access.arena, gates, entry);
    return true;
}

static bool all_passed(const struct json_value *gates)
{
    for (size_t i = 0; i < gates->count; i++) {
        const struct json_value *status = json_get_literal(gates->items[i], "status");
        if (!json_is_string(status, "PASS") && !json_is_string(status, baselines_gate_status)) {
            return false;
        }
    }
    return gates->count > 0;
}

bool verdict_core(struct pyaccess access, const struct gate_documents *documents, const struct check_table *table, struct json_value **core)
{
    struct json_value *gates = json_new(access.arena, JSON_ARRAY);
    for (size_t i = 0; i < documents->order->count; i++) {
        if (!add_gate(access, documents->order->items[i], documents->items[i], gates)) {
            return false;
        }
    }
    *core = json_new(access.arena, JSON_OBJECT);
    json_put_literal(access.arena, *core, "overall", json_literal(access.arena, all_passed(gates) ? "PASS" : "FAIL"));
    json_put_literal(access.arena, *core, "gates", gates);
    struct json_value *checks = verdict_checks_build(access.arena, table, documents, gates);
    json_put_literal(access.arena, *core, "checks", checks);
    json_put_literal(access.arena, *core, "classes", verdict_checks_classes(access.arena, checks));
    return true;
}

bool verdict_passes(const struct json_value *core)
{
    return json_is_string(json_get_literal(core, "overall"), "PASS");
}
