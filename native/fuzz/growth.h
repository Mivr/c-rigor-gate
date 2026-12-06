#ifndef RIGOR_FUZZ_GROWTH_H
#define RIGOR_FUZZ_GROWTH_H

#include "tracer.h"

struct fuzz_blocks {
    unsigned long *addresses;
    size_t count;
    unsigned long load_floor;
    const char **files;
};

struct fuzz_hits {
    unsigned char *reached;
    size_t count;
};

enum fuzz_growth { fuzz_growth_new, fuzz_growth_none, fuzz_growth_unavailable, fuzz_growth_late };

bool fuzz_blocks_read(struct arena *arena, const char *binary, struct fuzz_blocks *blocks);
size_t fuzz_blocks_index(const struct fuzz_blocks *blocks, unsigned long address);
bool fuzz_blocks_keep(const struct fuzz_setup *setup, const char *const *own_files, struct fuzz_blocks *blocks);
bool fuzz_trace_run(const struct fuzz_setup *setup, const char *const *arguments, const struct fuzz_blocks *blocks, struct fuzz_hits *hits);
enum fuzz_growth fuzz_growth_check(const struct fuzz_setup *setup);

#endif
