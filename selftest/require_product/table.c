#include "table.h"
#include "rt/require.h"

static const int32_t g_values[TABLE_CAP] = {10, 20, 30, 40};

int32_t table_get(uint32_t index) {
    rigor_require(index < TABLE_CAP);
    return g_values[index];
}
