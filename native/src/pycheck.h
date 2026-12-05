#ifndef RIGOR_PYCHECK_H
#define RIGOR_PYCHECK_H

#include "buffer.h"
#include "pyaccess.h"
#include "regex.h"
#include "text_set.h"

struct name_list {
    const char *const *names;
    size_t count;
};

enum pycheck_names { PYCHECK_NAMES_VALID, PYCHECK_NAMES_INVALID, PYCHECK_NAMES_DUPLICATED };

void pycheck_sorted_names(struct buffer *out, struct name_list names);
void pycheck_texts(struct buffer *out, const struct text *items, size_t count);
bool pycheck_contains(struct pyaccess access, const struct json_value *container, const char *key, bool *found);
bool pycheck_contains_text(struct pyaccess access, const struct json_value *container, struct text key, bool *found);
bool pycheck_exact_keys(const struct json_value *object, struct name_list names);
bool pycheck_only_keys(const struct json_value *object, struct name_list names);
bool pycheck_name_in(struct text name, struct name_list names);
enum pycheck_names pycheck_names(struct arena *arena, const struct json_value *value, const struct regex *pattern,
                                 struct text_set *set);
bool json_is_natural(const struct json_value *value);
int json_integer_compare(const struct json_value *left, const struct json_value *right);
int pycheck_number_compare(const struct json_value *left, const struct json_value *right);
bool json_natural_below(const struct json_value *natural, long long limit);

#endif
