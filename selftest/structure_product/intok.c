#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
/* The same shapes with fixed-width types, size_t, bool, char, an enum and pointers; plain int only in locals. */
enum int_mode { INT_MODE_A, INT_MODE_B };

struct int_rec {
    int64_t amount;
    uint8_t tag;
    char name[8];
    enum int_mode mode;
    bool live;
    const int *raw;
};

static const uint32_t int_limit = 3;

int32_t int_total(const struct int_rec *rec, int16_t scale, size_t count);

int32_t int_total(const struct int_rec *rec, int16_t scale, size_t count)
{
    int local = 0;
    for (size_t i = 0; i < count; i++) {
        if (rec->amount * scale > 0) {
            local += 1;
        }
    }
    return (int32_t)local + (int32_t)int_limit;
}
