#include "text.h"

#include <string.h>

struct text text_of(const char *zero_terminated)
{
    struct text value = {zero_terminated, strlen(zero_terminated)};
    return value;
}

bool text_equal(struct text left, struct text right)
{
    return left.length == right.length && (left.length == 0 || memcmp(left.bytes, right.bytes, left.length) == 0);
}

bool text_is(struct text value, const char *literal)
{
    return text_equal(value, text_of(literal));
}

int text_compare(struct text left, struct text right)
{
    size_t shorter = left.length < right.length ? left.length : right.length;
    int order = shorter == 0 ? 0 : memcmp(left.bytes, right.bytes, shorter);
    if (order != 0) {
        return order;
    }
    return (left.length > right.length) - (left.length < right.length);
}

bool text_starts_with(struct text value, struct text prefix)
{
    return value.length >= prefix.length && text_equal((struct text){value.bytes, prefix.length}, prefix);
}

bool text_ends_with(struct text value, struct text suffix)
{
    return value.length >= suffix.length &&
           text_equal((struct text){value.bytes + (value.length - suffix.length), suffix.length}, suffix);
}

struct text text_after_last(struct text value, char separator)
{
    size_t start = value.length;
    while (start > 0 && value.bytes[start - 1] != separator) {
        start--;
    }
    struct text tail = {value.bytes + start, value.length - start};
    return tail;
}
