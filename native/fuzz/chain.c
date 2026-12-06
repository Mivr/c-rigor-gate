#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include <stdint.h>
#include <string.h>

enum { chain_most = 32, call_bytes = 5, direct_call = 0xe8 };

enum chain_step { chain_broken, chain_on, chain_top };

struct chain_walk {
    unsigned long frame;
    unsigned long callee;
};

static bool called_directly(const struct fuzz_code *code, unsigned long back, unsigned long callee)
{
    unsigned char call[call_bytes];
    int32_t distance = 0;
    if (back < call_bytes || !fuzz_elf_code(&code->elf, back - call_bytes, sizeof call, call) || call[0] != direct_call) {
        return false;
    }
    memcpy(&distance, call + 1, sizeof distance);
    return back + (unsigned long)(long)distance == callee;
}

static enum chain_step chain_stepped(const struct fuzz_entries *entries, pid_t thread, struct chain_walk *walk)
{
    unsigned long words[2];
    if (!fuzz_bytes_read(thread, walk->frame, words, sizeof words) || words[1] < entries->base) {
        return chain_broken;
    }
    unsigned long back = words[1] - entries->base;
    const struct fuzz_function *next = fuzz_function_at(entries->code, back);
    if (next == NULL || !called_directly(entries->code, back, walk->callee) || words[0] <= walk->frame) {
        return chain_broken;
    }
    walk->frame = words[0];
    walk->callee = next->address;
    if ((next->owners & fuzz_owner_main) != 0) {
        return chain_top;
    }
    return (next->owners & fuzz_owner_fuzzer) != 0 ? chain_on : chain_broken;
}

static bool outer_holds(struct fuzz_entries *entries, pid_t thread, unsigned long frame)
{
    unsigned long words[2];
    if (!fuzz_bytes_read(thread, frame, words, sizeof words)) {
        return false;
    }
    unsigned long low = entries->base + entries->code->floor;
    unsigned long high = entries->base + entries->code->ceiling;
    entries->outer_frame = entries->outer_frame == 0 ? frame : entries->outer_frame;
    return (words[1] < low || words[1] >= high) && frame == entries->outer_frame;
}

bool fuzz_chain_holds(struct fuzz_entries *entries, pid_t thread, unsigned long frame)
{
    struct chain_walk walk = {frame, entries->code->caller.address};
    for (size_t depth = 0; depth < chain_most; depth++) {
        enum chain_step step = chain_stepped(entries, thread, &walk);
        entries->runner_caller = depth == 0 ? walk.callee : entries->runner_caller;
        if (step != chain_on) {
            return step == chain_top && outer_holds(entries, thread, walk.frame);
        }
    }
    return false;
}
