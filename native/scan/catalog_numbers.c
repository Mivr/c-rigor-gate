#include "catalog.h"

#include <limits.h>
#include <string.h>

struct scalar_type {
    const char *word;
    const char *type;
    size_t size;
    bool is_signed;
};

static const struct scalar_type scalar_types[SCALAR_COUNT] = {
    [SCALAR_NONE] = {"", "", 0, false},          [SCALAR_U8] = {"u8", "uint8_t", 1, false},   [SCALAR_U16] = {"u16", "uint16_t", 2, false},
    [SCALAR_U32] = {"u32", "uint32_t", 4, false}, [SCALAR_U64] = {"u64", "uint64_t", 8, false}, [SCALAR_I8] = {"i8", "int8_t", 1, true},
    [SCALAR_I16] = {"i16", "int16_t", 2, true},  [SCALAR_I32] = {"i32", "int32_t", 4, true},   [SCALAR_I64] = {"i64", "int64_t", 8, true},
    [SCALAR_CHAR] = {"char", "char", 1, false},
};

enum { BITS_PER_BYTE = 8, HEX_BASE = 16, DECIMAL_BASE = 10, OCTAL_BASE = 8, HEX_LETTER_VALUE = 10 };

size_t catalog_scalar_bytes(enum catalog_scalar scalar)
{
    return scalar < SCALAR_COUNT ? scalar_types[scalar].size : 0;
}

bool catalog_scalar_signed(enum catalog_scalar scalar)
{
    return scalar < SCALAR_COUNT && scalar_types[scalar].is_signed;
}

const char *catalog_scalar_name(enum catalog_scalar scalar)
{
    return scalar < SCALAR_COUNT ? scalar_types[scalar].word : "";
}

enum catalog_scalar catalog_scalar_of_type(struct text type)
{
    for (int scalar = SCALAR_U8; scalar < SCALAR_COUNT; scalar++) {
        if (text_is(type, scalar_types[scalar].type)) {
            return (enum catalog_scalar)scalar;
        }
    }
    return SCALAR_NONE;
}

void catalog_scalar_bounds(enum catalog_scalar scalar, struct catalog_number *low, struct catalog_number *high)
{
    unsigned bits = (unsigned)(catalog_scalar_bytes(scalar) * BITS_PER_BYTE);
    unsigned long long top = bits == sizeof(unsigned long long) * BITS_PER_BYTE ? ULLONG_MAX : (1ULL << bits) - 1;
    if (catalog_scalar_signed(scalar)) {
        *low = (struct catalog_number){true, (top >> 1) + 1};
        *high = (struct catalog_number){false, top >> 1};
        return;
    }
    *low = (struct catalog_number){false, 0};
    *high = (struct catalog_number){false, top};
}

static int digit_value(char symbol, unsigned base)
{
    int value = symbol >= '0' && symbol <= '9' ? symbol - '0' : -1;
    char lower = (char)(symbol | ' ');
    if (base == HEX_BASE && lower >= 'a' && lower <= 'f') {
        value = lower - 'a' + HEX_LETTER_VALUE;
    }
    return value >= 0 && (unsigned)value < base ? value : -1;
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

static unsigned base_of(struct text spelling, size_t end, size_t *start)
{
    bool hex = end > 2 && spelling.bytes[0] == '0' && (spelling.bytes[1] | ' ') == 'x';
    bool octal = !hex && end > 1 && spelling.bytes[0] == '0';
    *start = hex ? 2 : octal ? 1 : 0;
    return hex ? HEX_BASE : octal ? OCTAL_BASE : DECIMAL_BASE;
}

bool catalog_number_read(struct text spelling, struct catalog_number *number)
{
    size_t end = suffix_start(spelling);
    size_t start = 0;
    unsigned base = base_of(spelling, end, &start);
    number->negative = false;
    number->magnitude = 0;
    if (end == start || end + 3 < spelling.length) {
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

static struct catalog_number normal(bool negative, unsigned long long magnitude)
{
    return (struct catalog_number){negative && magnitude > 0, magnitude};
}

bool catalog_number_add(struct catalog_number *sum, struct catalog_number left, struct catalog_number right)
{
    if (left.negative == right.negative) {
        bool fits = left.magnitude <= ULLONG_MAX - right.magnitude;
        *sum = normal(left.negative, left.magnitude + right.magnitude);
        return fits;
    }
    bool left_larger = left.magnitude >= right.magnitude;
    unsigned long long difference = left_larger ? left.magnitude - right.magnitude : right.magnitude - left.magnitude;
    *sum = normal(left_larger ? left.negative : right.negative, difference);
    return true;
}

bool catalog_number_multiply(struct catalog_number *product, struct catalog_number left, struct catalog_number right)
{
    bool fits = left.magnitude == 0 || right.magnitude <= ULLONG_MAX / left.magnitude;
    *product = normal(left.negative != right.negative, left.magnitude * right.magnitude);
    return fits;
}

bool catalog_number_fits(struct catalog_number number, unsigned long long low_magnitude, unsigned long long high)
{
    return number.negative ? number.magnitude <= low_magnitude : number.magnitude <= high;
}
