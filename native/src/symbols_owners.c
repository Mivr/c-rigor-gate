#include "symbols.h"

#include <stdlib.h>
#include <string.h>

static int compare_owners(const void *left, const void *right)
{
    const struct symbol_owner *first = left;
    const struct symbol_owner *second = right;
    int order = text_compare(first->symbol, second->symbol);
    return order != 0 ? order : (first->order > second->order) - (first->order < second->order);
}

const struct symbol_owner *symbol_owner_find(const struct symbol_owners *owners, struct text symbol)
{
    size_t low = 0;
    size_t high = owners->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = text_compare(owners->items[middle].symbol, symbol);
        if (order == 0) {
            return &owners->items[middle];
        }
        low = order < 0 ? middle + 1 : low;
        high = order < 0 ? high : middle;
    }
    return NULL;
}

void symbol_owners_finish(struct symbol_owners *owners)
{
    if (owners->count > 1) {
        qsort(owners->items, owners->count, sizeof *owners->items, compare_owners);
    }
    size_t kept = 0;
    for (size_t i = 0; i < owners->count; i++) {
        if (kept == 0 || !text_equal(owners->items[kept - 1].symbol, owners->items[i].symbol)) {
            owners->items[kept++] = owners->items[i];
        }
    }
    owners->count = kept;
}
