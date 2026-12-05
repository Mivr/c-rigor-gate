#ifndef RIGOR_RESULTS_H
#define RIGOR_RESULTS_H

#include "failure.h"
#include "json.h"
#include "regex.h"

struct test_record {
    struct text test_id;
    struct text status;
    const struct json_value *asserts;
    const struct json_value *reason;
    struct text file;
    size_t line;
};

struct test_records {
    struct test_record *items;
    size_t count;
};

struct results_file {
    struct text name;
    struct test_records records;
    struct json_value *problems;
};

struct results_files {
    struct results_file *items;
    size_t count;
};

bool results_parse_directory(struct arena *arena, const char *directory, struct results_files *files, struct failure *failure);
bool results_parse_clean(struct arena *arena, const struct regex *pattern, struct text data, struct results_file *file);
bool results_parse_bytes(struct arena *arena, struct text name, struct text data, struct results_file *file);
struct test_records results_flatten(struct arena *arena, const struct results_files *files);
bool results_test_id(const struct regex *pattern, const struct json_value *value);
bool results_compile_test_id(struct arena *arena, struct regex *pattern);

#endif
