/* Checked conversions (T069, docs/conv.md): the one place an explicit cast to a narrower integer, from a floating
 * type to an integer, or from an integer to `bool` may stand. Each helper writes `*out` and returns CONV_OK only when
 * the value fits the target exactly (a float: its truncation toward zero fits); otherwise it returns CONV_RANGE and
 * leaves `*out` as it was. A NaN never fits.
 *
 * Gate-owned and header-only, like rt/require.h: a product lists `gate//rt:conv` in `deps` and includes "rt/conv.h".
 * The structure gate does not charge the casts below to the product (`unchecked-narrowing-cast`): the scanner sees that
 * the compiler read this file from the gate's own tree. Integers decoded into an enum go through a `c_enum` decoder. */
#ifndef RIGOR_RT_CONV_H
#define RIGOR_RT_CONV_H

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The casts below are the gate's only while this text means what it says. A product macro that renames a name the
 * helpers use would change them without a cast in product text: `#define uint16_t uint8_t` before this header makes
 * conv_size_to_u16 check against UINT16_MAX and then truncate to 8 bits. Keywords, reserved names and the toolchain's
 * macros (UINT16_MAX, INT_MAX, bool) are already refused by the semantic gate; this refuses the rest at compile time. */
#if defined(size_t) || defined(int8_t) || defined(int16_t) || defined(int32_t) || defined(int64_t) || \
    defined(uint8_t) || defined(uint16_t) || defined(uint32_t) || defined(uint64_t) || defined(value) || \
    defined(out) || defined(conv_status) || defined(CONV_OK) || defined(CONV_RANGE)
#error "rt/conv.h: a macro renames a name the checked conversions use (T069, docs/conv.md)"
#endif

enum conv_status { CONV_OK = 0, CONV_RANGE = 1 };

/* unsigned to a narrower unsigned */

static inline enum conv_status conv_size_to_u8(size_t value, uint8_t *out) {
    if (value > UINT8_MAX) {
        return CONV_RANGE;
    }
    *out = (uint8_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_size_to_u16(size_t value, uint16_t *out) {
    if (value > UINT16_MAX) {
        return CONV_RANGE;
    }
    *out = (uint16_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_size_to_u32(size_t value, uint32_t *out) {
    if (value > UINT32_MAX) {
        return CONV_RANGE;
    }
    *out = (uint32_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_u64_to_u8(uint64_t value, uint8_t *out) {
    if (value > UINT8_MAX) {
        return CONV_RANGE;
    }
    *out = (uint8_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_u64_to_u16(uint64_t value, uint16_t *out) {
    if (value > UINT16_MAX) {
        return CONV_RANGE;
    }
    *out = (uint16_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_u64_to_u32(uint64_t value, uint32_t *out) {
    if (value > UINT32_MAX) {
        return CONV_RANGE;
    }
    *out = (uint32_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_u32_to_u8(uint32_t value, uint8_t *out) {
    if (value > UINT8_MAX) {
        return CONV_RANGE;
    }
    *out = (uint8_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_u32_to_u16(uint32_t value, uint16_t *out) {
    if (value > UINT16_MAX) {
        return CONV_RANGE;
    }
    *out = (uint16_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_u16_to_u8(uint16_t value, uint8_t *out) {
    if (value > UINT8_MAX) {
        return CONV_RANGE;
    }
    *out = (uint8_t)value;
    return CONV_OK;
}

/* signed to a narrower signed */

static inline enum conv_status conv_i64_to_i32(int64_t value, int32_t *out) {
    if (value < INT32_MIN || value > INT32_MAX) {
        return CONV_RANGE;
    }
    *out = (int32_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_i64_to_i16(int64_t value, int16_t *out) {
    if (value < INT16_MIN || value > INT16_MAX) {
        return CONV_RANGE;
    }
    *out = (int16_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_i64_to_i8(int64_t value, int8_t *out) {
    if (value < INT8_MIN || value > INT8_MAX) {
        return CONV_RANGE;
    }
    *out = (int8_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_i32_to_i16(int32_t value, int16_t *out) {
    if (value < INT16_MIN || value > INT16_MAX) {
        return CONV_RANGE;
    }
    *out = (int16_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_i32_to_i8(int32_t value, int8_t *out) {
    if (value < INT8_MIN || value > INT8_MAX) {
        return CONV_RANGE;
    }
    *out = (int8_t)value;
    return CONV_OK;
}

/* across signedness, to a narrower type */

static inline enum conv_status conv_size_to_int(size_t value, int *out) {
    if (value > INT_MAX) {
        return CONV_RANGE;
    }
    *out = (int)value;
    return CONV_OK;
}

static inline enum conv_status conv_i64_to_u32(int64_t value, uint32_t *out) {
    if (value < 0 || value > UINT32_MAX) {
        return CONV_RANGE;
    }
    *out = (uint32_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_int_to_u8(int value, uint8_t *out) {
    if (value < 0 || value > UINT8_MAX) {
        return CONV_RANGE;
    }
    *out = (uint8_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_int_to_u16(int value, uint16_t *out) {
    if (value < 0 || value > UINT16_MAX) {
        return CONV_RANGE;
    }
    *out = (uint16_t)value;
    return CONV_OK;
}

/* floating to integer: the truncation toward zero must fit; NaN and the infinities never do */

static inline enum conv_status conv_double_to_i32(double value, int32_t *out) {
    if (!(value > -2147483649.0 && value < 2147483648.0)) {
        return CONV_RANGE;
    }
    *out = (int32_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_double_to_i64(double value, int64_t *out) {
    if (!(value >= -9223372036854775808.0 && value < 9223372036854775808.0)) {
        return CONV_RANGE;
    }
    *out = (int64_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_double_to_u32(double value, uint32_t *out) {
    if (!(value > -1.0 && value < 4294967296.0)) {
        return CONV_RANGE;
    }
    *out = (uint32_t)value;
    return CONV_OK;
}

static inline enum conv_status conv_double_to_u64(double value, uint64_t *out) {
    if (!(value > -1.0 && value < 18446744073709551616.0)) {
        return CONV_RANGE;
    }
    *out = (uint64_t)value;
    return CONV_OK;
}

/* integer to bool: only 0 and 1 are a bool */

static inline enum conv_status conv_u32_to_bool(uint32_t value, bool *out) {
    if (value > 1U) {
        return CONV_RANGE;
    }
    *out = (bool)value;
    return CONV_OK;
}

#endif
