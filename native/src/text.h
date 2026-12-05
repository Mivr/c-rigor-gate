#ifndef RIGOR_TEXT_H
#define RIGOR_TEXT_H

#include <stdbool.h>
#include <stddef.h>

struct text {
    const char *bytes;
    size_t length;
};

struct text text_of(const char *zero_terminated);
bool text_is(struct text value, const char *literal);
bool text_equal(struct text left, struct text right);
int text_compare(struct text left, struct text right);
bool text_starts_with(struct text value, struct text prefix);
bool text_ends_with(struct text value, struct text suffix);
struct text text_after_last(struct text value, char separator);

#endif
