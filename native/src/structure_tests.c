#include "structure_model.h"

#include <stdlib.h>

enum test_measure { TEST_BODY_LINES, TEST_PARAMS, TEST_NESTING, TEST_CYCLOMATIC, TEST_STATEMENTS };

struct test_limit {
    const char *rule;
    enum test_measure measure;
    long long value;
};

static const struct test_limit test_limits[] = {
    {"function-length", TEST_BODY_LINES, 30}, {"parameter-count", TEST_PARAMS, 4},          {"nesting-depth", TEST_NESTING, 3},
    {"cyclomatic-complexity", TEST_CYCLOMATIC, 10}, {"statement-count", TEST_STATEMENTS, 30},
};

static const long long test_file_lines = 500;
static const long long test_line_length = 160;

struct test_function {
    const struct structure *test;
    const struct structure_function *func;
    size_t sequence;
};

static struct json_value *measure_of(const struct structure_function *func, enum test_measure measure)
{
    switch (measure) {
    case TEST_BODY_LINES:
        return func->body_lines;
    case TEST_PARAMS:
        return func->params;
    case TEST_NESTING:
        return func->nesting;
    case TEST_CYCLOMATIC:
        return func->cyclomatic;
    default:
        return func->statements;
    }
}

static int compare_test_functions(const void *left, const void *right)
{
    const struct test_function *first = left;
    const struct test_function *second = right;
    int order = text_compare(first->func->key, second->func->key);
    order = order != 0 ? order : text_compare(first->func->file, second->func->file);
    order = order != 0 ? order : text_compare(first->test->label, second->test->label);
    return order != 0 ? order : (first->sequence > second->sequence) - (first->sequence < second->sequence);
}

static bool same_function(const struct test_function *left, const struct test_function *right)
{
    return text_equal(left->func->key, right->func->key) && text_equal(left->func->file, right->func->file);
}

static int compare_path_text(const void *wanted, const void *entry)
{
    return text_compare(*(const struct text *)wanted, ((const struct structure_file_entry *)entry)->fact->path);
}

static bool is_product_file(const struct structure_model *model, struct text path)
{
    return bsearch(&path, model->files, model->file_count, sizeof *model->files, compare_path_text) != NULL;
}

static void put_test_function(struct structure_model *model, struct json_value *finding, const struct structure *test, const struct structure_function *func)
{
    structure_put(model, finding, "module", test->label);
    structure_put(model, finding, "function", func->name);
    structure_put(model, finding, "file", func->file);
    structure_put_value(model, finding, "line", func->line);
}

static void test_over(struct structure_model *model, const struct structure *test, const struct structure_function *func, const struct test_limit *limit)
{
    struct json_value *measure = measure_of(func, limit->measure);
    struct json_value *bound = json_integer(model->arena, limit->value);
    if (measure == NULL || json_integer_compare(measure, bound) <= 0) {
        return;
    }
    struct json_value *finding = structure_finding(model, limit->rule, SEVERITY_ERROR);
    structure_put_value(model, finding, "value", measure);
    structure_put_value(model, finding, "limit", bound);
    put_test_function(model, finding, test, func);
}

static void test_function_findings(struct structure_model *model, const struct structure *test, const struct structure_function *func)
{
    if (func->split) {
        put_test_function(model, structure_finding(model, "split-function-body", SEVERITY_ERROR), test, func);
    }
    for (size_t i = 0; i < sizeof test_limits / sizeof test_limits[0]; i++) {
        if (!(func->split && test_limits[i].measure == TEST_BODY_LINES)) {
            test_over(model, test, func, &test_limits[i]);
        }
    }
}


static void test_file_over(struct structure_model *model, const struct structure *test, const struct structure_file *file, const char *rule)
{
    bool lines = text_is(text_of(rule), "file-length");
    struct json_value *measure = lines ? file->lines : file->longest_line;
    struct json_value *bound = json_integer(model->arena, lines ? test_file_lines : test_line_length);
    if (json_integer_compare(measure, bound) <= 0) {
        return;
    }
    struct json_value *finding = structure_finding(model, rule, SEVERITY_ERROR);
    structure_put_value(model, finding, "value", measure);
    structure_put_value(model, finding, "limit", bound);
    structure_put(model, finding, "module", test->label);
    structure_put(model, finding, "file", file->path);
}

struct test_file {
    const struct structure *test;
    const struct structure_file *file;
    size_t sequence;
};

static int compare_test_files(const void *left, const void *right)
{
    const struct test_file *first = left;
    const struct test_file *second = right;
    int order = text_compare(first->file->path, second->file->path);
    order = order != 0 ? order : text_compare(first->test->label, second->test->label);
    return order != 0 ? order : (first->sequence > second->sequence) - (first->sequence < second->sequence);
}

static size_t test_file_total(const struct structure_set *set)
{
    size_t total = 0;
    for (size_t i = 0; i < set->count; i++) {
        for (size_t j = 0; structure_is_exempt(&set->items[i]) && j < set->items[i].unit_count; j++) {
            total += set->items[i].units[j].file_count;
        }
    }
    return total;
}

static void add_test_files(const struct structure_model *model, const struct structure *test, struct test_file *found, size_t *count)
{
    for (size_t i = 0; i < test->unit_count; i++) {
        for (size_t j = 0; j < test->units[i].file_count; j++) {
            const struct structure_file *file = &test->units[i].files[j];
            if (!is_product_file(model, file->path)) {
                struct test_file entry = {test, file, *count};
                found[(*count)++] = entry;
            }
        }
    }
}

static void test_files(struct structure_model *model, const struct structure_set *set)
{
    struct test_file *found = arena_allocate(model->arena, (test_file_total(set) + 1) * sizeof *found);
    size_t count = 0;
    for (size_t i = 0; i < set->count; i++) {
        if (structure_is_exempt(&set->items[i])) {
            add_test_files(model, &set->items[i], found, &count);
        }
    }
    qsort(found, count, sizeof *found, compare_test_files);
    for (size_t i = 0; i < count; i++) {
        if (i == 0 || !text_equal(found[i].file->path, found[i - 1].file->path)) {
            test_file_over(model, found[i].test, found[i].file, "file-length");
            test_file_over(model, found[i].test, found[i].file, "line-length");
        }
    }
}

static size_t test_function_total(const struct structure_set *set)
{
    size_t total = 0;
    for (size_t i = 0; i < set->count; i++) {
        for (size_t j = 0; structure_is_exempt(&set->items[i]) && j < set->items[i].unit_count; j++) {
            total += set->items[i].units[j].function_count;
        }
    }
    return total;
}

static void add_test_functions(const struct structure_model *model, const struct structure *test, struct test_function *found, size_t *count)
{
    for (size_t i = 0; i < test->unit_count; i++) {
        for (size_t j = 0; j < test->units[i].function_count; j++) {
            const struct structure_function *func = &test->units[i].functions[j];
            if (!is_product_file(model, func->file)) {
                struct test_function entry = {test, func, *count};
                found[(*count)++] = entry;
            }
        }
    }
}

static void test_functions(struct structure_model *model, const struct structure_set *set)
{
    struct test_function *found = arena_allocate(model->arena, (test_function_total(set) + 1) * sizeof *found);
    size_t count = 0;
    for (size_t i = 0; i < set->count; i++) {
        if (structure_is_exempt(&set->items[i])) {
            add_test_functions(model, &set->items[i], found, &count);
        }
    }
    qsort(found, count, sizeof *found, compare_test_functions);
    for (size_t i = 0; i < count; i++) {
        if (i == 0 || !same_function(&found[i], &found[i - 1])) {
            test_function_findings(model, found[i].test, found[i].func);
        }
    }
}

void structure_test_findings(struct structure_model *model, const struct structure_set *set)
{
    test_functions(model, set);
    test_files(model, set);
}
