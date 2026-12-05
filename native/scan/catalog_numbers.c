#include "catalog.h"

#include <limits.h>
#include <string.h>

struct element_type {
    const char *name;
    size_t size;
    bool is_signed;
};

static const struct element_type element_types[] = {
    {"uint8_t", 1, false}, {"uint16_t", 2, false}, {"uint32_t", 4, false}, {"uint64_t", 8, false},
    {"int8_t", 1, true},   {"int16_t", 2, true},   {"int32_t", 4, true},   {"int64_t", 8, true},
};

enum { BITS_PER_BYTE = 8, HEX_BASE = 16, DECIMAL_BASE = 10, HEX_LETTER_VALUE = 10 };

static const struct element_type *element_named(struct text name)
{
    for (size_t i = 0; i < sizeof element_types / sizeof element_types[0]; i++) {
        if (text_is(name, element_types[i].name)) {
            return &element_types[i];
        }
    }
    return NULL;
}

bool catalog_element_size(struct text name, size_t *size)
{
    const struct element_type *type = element_named(name);
    *size = type == NULL ? 0 : type->size;
    return type != NULL;
}

void catalog_element_bounds(struct text name, struct catalog_number *low, struct catalog_number *high)
{
    const struct element_type *type = element_named(name);
    unsigned bits = type == NULL ? 0 : (unsigned)(type->size * BITS_PER_BYTE);
    unsigned long long top = bits == sizeof(unsigned long long) * BITS_PER_BYTE ? ULLONG_MAX : (1ULL << bits) - 1;
    if (type != NULL && type->is_signed) {
        *low = (struct catalog_number){true, (top >> 1) + 1};
        *high = (struct catalog_number){false, top >> 1};
        return;
    }
    *low = (struct catalog_number){false, 0};
    *high = (struct catalog_number){false, top};
}

static int digit_value(char symbol, unsigned base)
{
    if (symbol >= '0' && symbol <= '9') {
        return symbol - '0';
    }
    char lower = (char)(symbol | ' ');
    bool letter = base == HEX_BASE && lower >= 'a' && lower <= 'f';
    return letter ? lower - 'a' + HEX_LETTER_VALUE : -1;
}

static size_t suffix_start(struct text spelling)
{
    size_t end = spelling.length;
    while (end > 0 && strchr("uUlL", spelling.bytes[end - 1]) != NULL) {
        end--;
    }
    return end;
}

static bool add_digit(unsigned long long *magnitude, unsigned base, int digit)
{
    if (digit < 0 || *magnitude > (ULLONG_MAX - (unsigned long long)digit) / base) {
        return false;
    }
    *magnitude = *magnitude * base + (unsigned long long)digit;
    return true;
}

static bool is_hex_prefix(struct text spelling, size_t end)
{
    return end > 2 && spelling.bytes[0] == '0' && (spelling.bytes[1] | ' ') == 'x';
}

bool catalog_number_read(struct text spelling, struct catalog_number *number)
{
    size_t end = suffix_start(spelling);
    bool hex = is_hex_prefix(spelling, end);
    size_t start = hex ? 2 : 0;
    unsigned base = hex ? HEX_BASE : DECIMAL_BASE;
    bool octal = !hex && end > 1 && spelling.bytes[0] == '0';
    number->negative = false;
    number->magnitude = 0;
    if (end == start || octal) {
        return false;
    }
    for (size_t i = start; i < end; i++) {
        if (!add_digit(&number->magnitude, base, digit_value(spelling.bytes[i], base))) {
            return false;
        }
    }
    return true;
}

int catalog_number_compare(struct catalog_number left, struct catalog_number right)
{
    bool left_below = left.negative && left.magnitude > 0;
    bool right_below = right.negative && right.magnitude > 0;
    if (left_below != right_below) {
        return left_below ? -1 : 1;
    }
    int order = left.magnitude < right.magnitude ? -1 : left.magnitude > right.magnitude ? 1 : 0;
    return left_below ? -order : order;
}

struct text catalog_number_text(struct arena *arena, struct catalog_number number)
{
    struct buffer spelled;
    buffer_start(&spelled, arena);
    if (number.negative && number.magnitude > 0) {
        buffer_add_byte(&spelled, '-');
    }
    buffer_add_unsigned(&spelled, number.magnitude);
    return buffer_text(&spelled);
}
