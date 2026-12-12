#include "verdict_check.h"

#include "json_read.h"
#include "json_write.h"
#include "native_text.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "pyvalue.h"
#include "sha256.h"
#include "verdict_inputs.h"
#include "verdict_recheck.h"

struct checking {
    struct signing signing;
    const struct verdict_request *request;
    struct json_value *problems;
};

struct plain_expectation {
    enum verdict_expectation option;
    const char *key;
};

struct file_expectation {
    enum verdict_expectation option;
    const char *key;
    const char *absent;
};

static const struct file_expectation baselines_file = {EXPECT_BASELINES, "baselines_sha256", "baselines_sha256 is null (no baselines/), expected "};
static const struct file_expectation hashed_files[] = {
    {EXPECT_ARCHITECTURE, "architecture_sha256", "architecture_sha256 is null (no architecture.toml), expected "},
    {EXPECT_DECOUPLING, "decoupling_sha256", "decoupling_sha256 is null (no decoupling.toml), expected "},
    {EXPECT_DECOUPLING_BASELINE, "decoupling_baseline_sha256", "decoupling_baseline_sha256 is null (no decoupling-baseline.toml), expected "}};
enum { HASHED_FILE_COUNT = sizeof hashed_files / sizeof hashed_files[0] };

static void add_problem(const struct checking *checking, const struct buffer *problem)
{
    struct arena *arena = checking->signing.arena;
    json_append(arena, checking->problems, json_string(arena, buffer_text(problem)));
}

static void add_text_problem(const struct checking *checking, const char *before, struct text value)
{
    struct buffer problem;
    buffer_start(&problem, checking->signing.arena);
    buffer_add_string(&problem, before);
    buffer_add_text(&problem, value);
    add_problem(checking, &problem);
}

static void add_literal_problem(const struct checking *checking, const char *problem)
{
    add_text_problem(checking, problem, text_of(""));
}

static void add_difference(const struct checking *checking, const char *key, const struct json_value *value, struct text wanted)
{
    struct buffer problem;
    buffer_start(&problem, checking->signing.arena);
    buffer_add_string(&problem, key);
    buffer_add_string(&problem, " is ");
    pystr_value(&problem, value);
    buffer_add_string(&problem, ", expected ");
    buffer_add_text(&problem, wanted);
    add_problem(checking, &problem);
}

static bool is_expected(const struct json_value *value, struct text wanted)
{
    return wanted.bytes == NULL || (value->kind == JSON_STRING && text_equal(value->string, wanted));
}

static void check_plain(const struct checking *checking, const struct json_value *inputs)
{
    static const struct plain_expectation plain[] = {
        {EXPECT_HEAD, "head"},           {EXPECT_GATE, "gate_sha"},          {EXPECT_POLICY, "policy_sha256"},
        {EXPECT_SIM_SALT, "sim_salt_id"}, {EXPECT_SIM_SPEC, "sim_spec_sha256"}, {EXPECT_WORKER_IMAGE, "worker_image_sha256"}};
    for (size_t i = 0; i < sizeof plain / sizeof plain[0]; i++) {
        const struct json_value *value = json_get_literal(inputs, plain[i].key);
        struct text wanted = checking->request->expected[plain[i].option];
        if (!is_expected(value, wanted)) {
            add_difference(checking, plain[i].key, value, wanted);
        }
    }
}

static void check_bundle(const struct checking *checking, const struct json_value *inputs, enum verdict_expectation option)
{
    const char *key = option == EXPECT_WITNESS ? "witness_sha256" : option == EXPECT_ORACLE ? "oracle_sha256" : "perf_sha256";
    const char *absent = option == EXPECT_WITNESS  ? "witness_sha256 is null (graded without --witness), expected "
                         : option == EXPECT_ORACLE ? "oracle_sha256 is null (graded without --oracle), expected "
                                                   : "perf_sha256 is null (graded without --perf), expected ";
    const struct json_value *value = json_get_literal(inputs, key);
    struct text wanted = checking->request->expected[option];
    if (wanted.bytes != NULL && value->kind == JSON_NULL) {
        add_text_problem(checking, absent, wanted);
    } else if (!is_expected(value, wanted)) {
        add_difference(checking, key, value, wanted);
    }
}

static void check_perf(const struct checking *checking, const struct json_value *inputs)
{
    struct text wanted = checking->request->expected[EXPECT_PERF];
    const struct json_value *value = json_get_literal(inputs, "perf_sha256");
    if (wanted.bytes == NULL || !text_is(wanted, "none")) {
        check_bundle(checking, inputs, EXPECT_PERF);
    } else if (value->kind != JSON_NULL) {
        add_difference(checking, "perf_sha256", value, text_of("none (graded without --perf)"));
    }
}

static void check_file(const struct checking *checking, const struct json_value *inputs, const struct file_expectation *file)
{
    const struct json_value *value = json_get_literal(inputs, file->key);
    struct text wanted = checking->request->expected[file->option];
    bool bound = json_is_truthy(value);
    if (bound ? is_expected(value, wanted) : wanted.bytes == NULL || text_is(wanted, "none")) {
        return;
    }
    if (bound) {
        add_difference(checking, file->key, value, wanted);
        return;
    }
    add_text_problem(checking, file->absent, wanted);
}

static void check_files(const struct checking *checking, const struct json_value *inputs, long long format)
{
    bool asked = false;
    check_file(checking, inputs, &baselines_file);
    for (size_t i = 0; i < HASHED_FILE_COUNT; i++) {
        if (format >= VERDICT_FORMAT) {
            check_file(checking, inputs, &hashed_files[i]);
        }
        asked = asked || checking->request->expected[hashed_files[i].option].bytes != NULL;
    }
    if (asked && format < VERDICT_FORMAT) {
        add_literal_problem(checking, "verdict format 1 predates the architecture and decoupling hashes");
    }
}

static void check_grade(const struct checking *checking, const struct json_value *core, const struct json_value *inputs)
{
    const struct json_value *uncached = json_get_literal(inputs, "uncached");
    const struct json_value *said = json_get_literal(core, "uncached");
    const struct json_value none = {.kind = JSON_NULL};
    if (json_get_literal(inputs, "gate_clean")->kind != JSON_TRUE) {
        add_literal_problem(checking, "the gate tree was dirty");
    }
    if (!pyvalue_equal(said == NULL ? &none : said, uncached)) {
        add_literal_problem(checking, "core.uncached disagrees with inputs.uncached");
    }
    if (checking->request->require_uncached && uncached->kind != JSON_TRUE) {
        add_literal_problem(checking, "not an --uncached grade");
    }
    const struct json_value *tier = json_get_literal(inputs, "tier");
    if (!is_expected(tier, checking->request->tier)) {
        add_difference(checking, "tier", tier, checking->request->tier);
    }
}

static void check_missing(const struct checking *checking, const struct json_value *inputs, long long format)
{
    struct arena *arena = checking->signing.arena;
    const struct json_value *missing = verdict_inputs_missing(arena, inputs, format);
    for (size_t i = 0; i < missing->count; i++) {
        struct buffer problem;
        buffer_start(&problem, arena);
        buffer_add_string(&problem, "input ");
        buffer_add_text(&problem, missing->items[i]->string);
        buffer_add_string(&problem, " is missing or malformed");
        add_problem(checking, &problem);
    }
}

static void check_inputs(const struct checking *checking, const struct json_value *core, long long format)
{
    const struct json_value *inputs = json_get_literal(core, "inputs");
    if (inputs == NULL || !verdict_inputs_complete(checking->signing.arena, inputs, format)) {
        add_literal_problem(checking, "core has no well-formed inputs");
        return;
    }
    check_missing(checking, inputs, format);
    check_grade(checking, core, inputs);
    check_plain(checking, inputs);
    check_bundle(checking, inputs, EXPECT_WITNESS);
    check_bundle(checking, inputs, EXPECT_ORACLE);
    check_perf(checking, inputs);
    check_files(checking, inputs, format);
}

static bool check_digest(const struct checking *checking, const struct json_value *document, const struct json_value *core, bool *right)
{
    struct text bytes;
    struct buffer digest;
    if (!json_canonical_bytes(checking->signing.arena, core, &bytes, checking->signing.failure)) {
        return false;
    }
    buffer_start(&digest, checking->signing.arena);
    sha256_hex(&digest, bytes);
    const struct json_value *said = json_get_literal(document, "core_sha256");
    *right = said->kind == JSON_STRING && text_equal(said->string, buffer_text(&digest));
    if (!*right) {
        add_literal_problem(checking, "core_sha256 does not match core");
    }
    return true;
}

static void check_overall(const struct checking *checking, const struct json_value *core)
{
    const struct json_value *overall = json_get_literal(core, "overall");
    const struct json_value none = {.kind = JSON_NULL};
    if (overall != NULL && json_is_string(overall, "PASS")) {
        return;
    }
    struct buffer problem;
    buffer_start(&problem, checking->signing.arena);
    buffer_add_string(&problem, "overall is ");
    pyrepr_value(&problem, overall == NULL ? &none : overall);
    buffer_add_string(&problem, ", not PASS");
    add_problem(checking, &problem);
}

static bool read_format(const struct checking *checking, const struct json_value *core, long long *format)
{
    const struct json_value *given = json_get_literal(core, "format");
    *format = VERDICT_FORMAT_FIRST;
    if (given == NULL) {
        return true;
    }
    if (json_is_integer(given) && given->integer >= VERDICT_FORMAT_FIRST && given->integer <= VERDICT_FORMAT) {
        *format = given->integer;
        return true;
    }
    struct buffer problem;
    buffer_start(&problem, checking->signing.arena);
    buffer_add_string(&problem, "verdict format ");
    pyrepr_value(&problem, given);
    buffer_add_string(&problem, " is not known");
    add_problem(checking, &problem);
    return false;
}

static void check_core(const struct checking *checking, const struct json_value *core)
{
    long long format = VERDICT_FORMAT_FIRST;
    check_overall(checking, core);
    if (read_format(checking, core, &format)) {
        check_inputs(checking, core, format);
    }
    verdict_recheck(checking->signing.arena, core, checking->problems);
}

static bool check_document(const struct checking *checking, const struct json_value *document)
{
    static const char *const keys[] = {"core", "core_sha256", "metadata"};
    bool right = false;
    if (document->kind != JSON_OBJECT || !pycheck_exact_keys(document, (struct name_list){keys, 3})) {
        add_literal_problem(checking, "verdict has the wrong shape");
        return true;
    }
    const struct json_value *core = json_get_literal(document, "core");
    if (core->kind != JSON_OBJECT) {
        add_literal_problem(checking, "core is not an object");
        return true;
    }
    if (!check_digest(checking, document, core, &right)) {
        return false;
    }
    if (right) {
        check_core(checking, core);
    }
    return true;
}

static bool check_signed(const struct checking *checking)
{
    struct failure problem;
    failure_clear(&problem);
    struct json_value *document = NULL;
    if (json_parse(checking->signing.arena, checking->request->data, &document, &problem)) {
        return check_document(checking, document);
    }
    if (!failure_is_value_error(&problem)) {
        return failure_raise(checking->signing.failure, problem.kind, problem.message);
    }
    add_text_problem(checking, "verdict is not valid JSON: ", problem.message);
    return true;
}

bool verdict_check(struct signing signing, const struct verdict_request *request, struct json_value *problems)
{
    struct checking checking = {signing, request, problems};
    struct signature_check check = {request->data, request->signature, request->allowed_signers, signatures_verdict_namespace};
    bool valid = false;
    if (!file_is_regular(request->signature)) {
        add_text_problem(&checking, "no signature file ", native_text_decode(signing.arena, request->signature));
        return true;
    }
    if (!signatures_have_signer(signing, &check, &valid)) {
        return false;
    }
    if (!valid) {
        add_text_problem(&checking, "signature is not valid for an allowed signer in namespace ", text_of(signatures_verdict_namespace));
        return true;
    }
    return check_signed(&checking);
}
