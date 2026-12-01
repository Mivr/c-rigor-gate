#include "unicode_table.h"

static size_t range_index(struct unicode_ranges ranges, unsigned long code_point)
{
    size_t low = 0;
    size_t high = ranges.count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (code_point < ranges.items[middle].first) {
            high = middle;
        } else if (code_point > ranges.items[middle].last) {
            low = middle + 1;
        } else {
            return middle;
        }
    }
    return ranges.count;
}

static size_t shift_index(struct unicode_shifts shifts, unsigned long code_point)
{
    size_t low = 0;
    size_t high = shifts.count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (code_point < shifts.items[middle].first) {
            high = middle;
        } else if (code_point > shifts.items[middle].last) {
            low = middle + 1;
        } else {
            return middle;
        }
    }
    return shifts.count;
}

static size_t expansion_index(struct unicode_expansions expansions, unsigned long code_point)
{
    size_t low = 0;
    size_t high = expansions.count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (code_point < expansions.items[middle].code_point) {
            high = middle;
        } else if (code_point > expansions.items[middle].code_point) {
            low = middle + 1;
        } else {
            return middle;
        }
    }
    return expansions.count;
}

static unsigned int range_value(struct unicode_ranges ranges, unsigned long code_point)
{
    size_t index = range_index(ranges, code_point);
    return index < ranges.count ? ranges.items[index].value : 0;
}

static bool shift_map(struct unicode_shifts shifts, unsigned long code_point, struct unicode_mapping *mapping)
{
    size_t index = shift_index(shifts, code_point);
    if (index == shifts.count) {
        return false;
    }
    const struct unicode_shift *shift = &shifts.items[index];
    unsigned long offset = code_point - shift->first;
    if (offset % shift->step != 0) {
        return false;
    }
    mapping->count = 1;
    mapping->single = shift->target + offset;
    return true;
}

static bool expansion_map(struct unicode_expansions expansions, unsigned long code_point, struct unicode_mapping *mapping)
{
    size_t index = expansion_index(expansions, code_point);
    if (index == expansions.count) {
        return false;
    }
    mapping->count = expansions.items[index].length;
    mapping->items = unicode_table_expansion_data().items + expansions.items[index].offset;
    return true;
}

unsigned int unicode_combining_class(unsigned long code_point)
{
    return range_value(unicode_table_combining_classes(), code_point);
}

const struct unicode_range *unicode_identifier_run(unsigned long code_point)
{
    struct unicode_ranges ranges = unicode_table_identifier_ranges();
    size_t index = range_index(ranges, code_point);
    return index < ranges.count ? &ranges.items[index] : NULL;
}

unsigned int unicode_identifier_flags(unsigned long code_point)
{
    return range_value(unicode_table_identifier_ranges(), code_point);
}

struct unicode_mapping unicode_decomposition(unsigned long code_point, bool compatibility)
{
    struct unicode_mapping mapping = {0, code_point, NULL};
    if (shift_map(unicode_table_canonical_singles(), code_point, &mapping)) {
        return mapping;
    }
    if (expansion_map(unicode_table_canonical_expansions(), code_point, &mapping) || !compatibility) {
        return mapping;
    }
    if (!shift_map(unicode_table_compatibility_singles(), code_point, &mapping)) {
        expansion_map(unicode_table_compatibility_expansions(), code_point, &mapping);
    }
    return mapping;
}

struct unicode_mapping unicode_folding(unsigned long code_point)
{
    struct unicode_mapping mapping = {0, code_point, NULL};
    if (!shift_map(unicode_table_folding_shifts(), code_point, &mapping)) {
        expansion_map(unicode_table_folding_expansions(), code_point, &mapping);
    }
    return mapping;
}

struct unicode_mapping unicode_lowering(unsigned long code_point)
{
    struct unicode_mapping mapping = {0, code_point, NULL};
    if (!shift_map(unicode_table_lowering_shifts(), code_point, &mapping)) {
        expansion_map(unicode_table_lowering_expansions(), code_point, &mapping);
    }
    return mapping;
}

static int compare_pair(const struct unicode_pair *pair, unsigned long first, unsigned long second)
{
    if (pair->first != first) {
        return pair->first < first ? -1 : 1;
    }
    if (pair->second != second) {
        return pair->second < second ? -1 : 1;
    }
    return 0;
}

static size_t pair_lower_bound(struct unicode_pairs pairs, unsigned long first, unsigned long second)
{
    size_t low = 0;
    size_t high = pairs.count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (compare_pair(&pairs.items[middle], first, second) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

unsigned long unicode_composition(unsigned long first, unsigned long second)
{
    struct unicode_pairs pairs = unicode_table_compositions();
    size_t index = pair_lower_bound(pairs, first, second);
    if (index < pairs.count && compare_pair(&pairs.items[index], first, second) == 0) {
        return pairs.items[index].composite;
    }
    return 0;
}

bool unicode_starts_composition(unsigned long code_point)
{
    struct unicode_pairs pairs = unicode_table_compositions();
    size_t index = pair_lower_bound(pairs, code_point, 0);
    return index < pairs.count && pairs.items[index].first == code_point;
}
