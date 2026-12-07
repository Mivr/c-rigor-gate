#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "selftest/scratch_st/linked/blob.h"
#include "selftest/scratch_st/linked/mode.h"

size_t user_total(void);

size_t user_total(void)
{
    enum mode chosen = MODE_OFF;
    size_t first = linked_blob[0];
    if (mode_decode(linked_blob[1], &chosen) && chosen == MODE_ON) {
        return linked_blob_len + first;
    }
    return first;
}
