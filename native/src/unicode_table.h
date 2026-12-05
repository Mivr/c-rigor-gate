#ifndef RIGOR_UNICODE_TABLE_H
#define RIGOR_UNICODE_TABLE_H

#include <stdbool.h>
#include <stddef.h>

struct unicode_range {
    unsigned int first;
    unsigned int last;
    unsigned int value;
};

struct unicode_shift {
    unsigned int first;
    unsigned int last;
    unsigned int target;
    unsigned int step;
};

struct unicode_expansion {
    unsigned int code_point;
    unsigned int offset;
    unsigned int length;
};

struct unicode_pair {
    unsigned int first;
    unsigned int second;
    unsigned int composite;
};

struct unicode_ranges {
    const struct unicode_range *items;
    size_t count;
};

struct unicode_shifts {
    const struct unicode_shift *items;
    size_t count;
};

struct unicode_expansions {
    const struct unicode_expansion *items;
    size_t count;
};

struct unicode_pairs {
    const struct unicode_pair *items;
    size_t count;
};

struct unicode_values {
    const unsigned int *items;
    size_t count;
};

struct unicode_mapping {
    size_t count;
    unsigned long single;
    const unsigned int *items;
};

struct unicode_shifts unicode_table_canonical_singles(void);
struct unicode_shifts unicode_table_compatibility_singles(void);
struct unicode_shifts unicode_table_folding_shifts(void);
struct unicode_expansions unicode_table_canonical_expansions(void);
struct unicode_expansions unicode_table_compatibility_expansions(void);
struct unicode_expansions unicode_table_folding_expansions(void);
struct unicode_shifts unicode_table_lowering_shifts(void);
struct unicode_expansions unicode_table_lowering_expansions(void);
struct unicode_values unicode_table_expansion_data(void);
struct unicode_ranges unicode_table_combining_classes(void);
struct unicode_ranges unicode_table_identifier_ranges(void);
struct unicode_pairs unicode_table_compositions(void);

unsigned int unicode_combining_class(unsigned long code_point);
const struct unicode_range *unicode_identifier_run(unsigned long code_point);
unsigned int unicode_identifier_flags(unsigned long code_point);
struct unicode_mapping unicode_decomposition(unsigned long code_point, bool compatibility);
struct unicode_mapping unicode_folding(unsigned long code_point);
struct unicode_mapping unicode_lowering(unsigned long code_point);
unsigned long unicode_composition(unsigned long first, unsigned long second);
bool unicode_starts_composition(unsigned long code_point);

#endif
