#include "pynumber.h"

#include "buffer.h"
#include "pycheck.h"
#include "pydigits.h"
#include "pyvalue.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>

enum pynumber_order pynumber_compare(const struct json_value *left, const struct json_value *right)
{
    if (pyvalue_is_nan(left) || pyvalue_is_nan(right)) {
        return PYNUMBER_UNORDERED;
    }
    int order = pycheck_number_compare(left, right);
    return order == 0 ? PYNUMBER_EQUAL : order < 0 ? PYNUMBER_LESS : PYNUMBER_GREATER;
}

static bool refuse_operands(struct pyaccess access, const struct json_value *left, const struct json_value *right)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "unsupported operand type(s) for +: '");
    buffer_add_string(&message, json_type_name(left));
    buffer_add_string(&message, "' and '");
    buffer_add_string(&message, json_type_name(right));
    buffer_add_byte(&message, '\'');
    return pyaccess_raise(access, "TypeError", buffer_text(&message));
}

static bool as_double(struct pyaccess access, const struct json_value *value, double *number)
{
    if (value->kind == JSON_FLOAT) {
        *number = value->real;
        return true;
    }
    if (value->digits.length == 0) {
        *number = value->kind == JSON_INTEGER ? (double)value->integer : value->kind == JSON_TRUE ? 1.0 : 0.0;
        return true;
    }
    *number = strtod(arena_copy(access.arena, value->digits.bytes, value->digits.length), NULL);
    return isfinite(*number) || pyaccess_raise(access, "OverflowError", text_of("int too large to convert to float"));
}

static long long small_integer(const struct json_value *value)
{
    return value->kind == JSON_INTEGER ? value->integer : value->kind == JSON_TRUE ? 1 : 0;
}

static bool is_small_integer(const struct json_value *value)
{
    return value->kind != JSON_FLOAT && pyvalue_is_number(value) && value->digits.length == 0;
}

static bool sum_fits(long long left, long long right)
{
    return right >= 0 ? left <= LLONG_MAX - right : left >= LLONG_MIN - right;
}

static struct json_value *add_integers(struct arena *arena, const struct json_value *left, const struct json_value *right)
{
    long long first = small_integer(left);
    long long second = small_integer(right);
    if (left->digits.length > 0 || right->digits.length > 0 || !sum_fits(first, second)) {
        return pydigits_add(arena, left, right);
    }
    return json_integer(arena, first + second);
}

bool pynumber_add(struct pyaccess access, const struct json_value *left, const struct json_value *right, struct json_value **sum)
{
    if (!pyvalue_is_number(left) || !pyvalue_is_number(right)) {
        return refuse_operands(access, left, right);
    }
    if (left->kind != JSON_FLOAT && right->kind != JSON_FLOAT) {
        *sum = add_integers(access.arena, left, right);
        return true;
    }
    double first = 0.0;
    double second = 0.0;
    if (!as_double(access, left, &first) || !as_double(access, right, &second)) {
        return false;
    }
    *sum = json_float(access.arena, first + second);
    return true;
}

void pynumber_sum_start(struct arena *arena, struct pynumber_sum *sum)
{
    sum->total = json_integer(arena, 0);
    sum->compensation = 0.0;
    sum->phase = PYNUMBER_INTEGERS;
}

static void add_compensated(struct pynumber_sum *sum, double item)
{
    double before = sum->total->real;
    double after = before + item;
    bool keeps_total = fabs(before) >= fabs(item);
    sum->compensation += keeps_total ? (before - after) + item : (item - after) + before;
    sum->total->real = after;
}

struct json_value *pynumber_sum_finish(struct arena *arena, const struct pynumber_sum *sum)
{
    bool corrects = sum->phase == PYNUMBER_FLOATS && sum->compensation != 0.0 && isfinite(sum->compensation);
    return corrects ? json_float(arena, sum->total->real + sum->compensation) : sum->total;
}

static bool add_small_integer(struct pynumber_sum *sum, long long item)
{
    if (sum->phase == PYNUMBER_FLOATS) {
        sum->total->real += (double)item;
        return true;
    }
    if (sum->phase == PYNUMBER_INTEGERS && sum_fits(sum->total->integer, item)) {
        sum->total->integer += item;
        return true;
    }
    return false;
}

bool pynumber_sum_add(struct pyaccess access, struct pynumber_sum *sum, const struct json_value *item)
{
    if (sum->phase == PYNUMBER_FLOATS && item->kind == JSON_FLOAT) {
        add_compensated(sum, item->real);
        return true;
    }
    if (is_small_integer(item) && add_small_integer(sum, small_integer(item))) {
        return true;
    }
    sum->total = pynumber_sum_finish(access.arena, sum);
    if (!pynumber_add(access, sum->total, item, &sum->total)) {
        return false;
    }
    bool starts_floats = sum->phase == PYNUMBER_INTEGERS && sum->total->kind == JSON_FLOAT;
    sum->phase = starts_floats ? PYNUMBER_FLOATS : PYNUMBER_OBJECTS;
    return true;
}
