#include "calc.h"

int32_t calc_score(const int32_t *values, size_t count, int32_t low, int32_t high)
{
    int32_t score = 0;
    for (size_t i = 0; i < count; i++) {
        if (values[i] >= low) {
            if (values[i] <= high) {
                score += 2;
            } else {
                score += 5;
            }
        } else {
            score -= 1;
        }
    }
    return score;
}
