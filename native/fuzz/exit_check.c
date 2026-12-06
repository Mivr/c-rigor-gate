#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include <string.h>

enum {
    stub_bytes = 144,
    stub_words = stub_bytes / 8,
    lock_offset = 2,
    callback_offset = 14,
    each_chunk_offset = 26,
    unlock_offset = 38,
    check_offset = 50,
    part_offset = 72,
    callback_start = 88,
    user_begin_offset = 94,
    red_zone = 512,
    stack_alignment = 16,
    exit_checked = 99,
    leak_exit = 23,
    unchecked_exit = 71
};

static const unsigned char stub_template[stub_bytes] = {
    0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd0, 0x48, 0xbf, 0, 0, 0, 0, 0, 0, 0, 0, 0x31, 0xf6,
    0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd0, 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd0,
    0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd0, 0x89, 0xc7, 0x83, 0xc7, exit_checked, 0xb8, 0xe7, 0x00, 0x00, 0x00, 0x0f, 0x05,
    0xeb, 0xfe, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
    0x48, 0x83, 0xec, 0x08, 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xd0, 0x48, 0x83, 0xc4, 0x08, 0x48, 0x85, 0xc0, 0x74, 0x1a,
    0x80, 0x78, 0xf0, 0x02, 0x75, 0x14, 0x0f, 0xb6, 0x48, 0xf1, 0x89, 0xca, 0x83, 0xe2, 0x0c, 0x83, 0xfa, 0x0c, 0x75, 0x06,
    0x80, 0xe1, 0xf3, 0x88, 0x48, 0xf1, 0xc3, 0xcc, 0xcc, 0xcc, 0xcc};

static unsigned long stub_place(const struct fuzz_entries *entries)
{
    return entries->base + entries->code->caller.address;
}

static void address_put(unsigned char *stub, size_t offset, unsigned long address)
{
    memcpy(stub + offset, &address, sizeof address);
}

static void stub_filled(const struct fuzz_entries *entries, unsigned char *stub)
{
    const struct fuzz_lsan *lsan = &entries->code->lsan;
    memcpy(stub, stub_template, stub_bytes);
    address_put(stub, lock_offset, entries->base + lsan->lock.address);
    address_put(stub, callback_offset, stub_place(entries) + callback_start);
    address_put(stub, each_chunk_offset, entries->base + lsan->each_chunk.address);
    address_put(stub, unlock_offset, entries->base + lsan->unlock.address);
    address_put(stub, check_offset, entries->base + entries->code->leak_check.address);
    address_put(stub, user_begin_offset, entries->base + lsan->user_begin.address);
}

bool fuzz_exit_injected(struct fuzz_entries *entries, pid_t thread, struct user_regs_struct *registers)
{
    unsigned char stub[stub_bytes];
    unsigned long place = stub_place(entries);
    bool written = entries->code->caller.size >= stub_bytes;
    stub_filled(entries, stub);
    for (size_t i = 0; written && i < stub_words; i++) {
        unsigned long word = 0;
        memcpy(&word, stub + i * sizeof word, sizeof word);
        written = fuzz_word_write(thread, place + i * sizeof word, word);
    }
    if (written) {
        registers->rip = place;
        registers->rsp = (registers->rsp - red_zone) & ~(unsigned long)(stack_alignment - 1);
    }
    return written;
}

void fuzz_exit_parting(void *context, pid_t thread, struct user_regs_struct *registers)
{
    struct fuzz_entries *entries = context;
    (void)thread;
    if (entries->injected) {
        registers->rip = stub_place(entries) + part_offset;
        registers->orig_rax = ~0ULL;
    }
}

void fuzz_exit_settle(const struct fuzz_entries *entries, struct fuzz_tally *tally)
{
    bool clean = entries->injected && tally->code == exit_checked;
    bool leaked = entries->injected && tally->code == exit_checked + 1;
    bool claimed = tally->code == 0 || tally->code == exit_checked || tally->code == exit_checked + 1;
    tally->unchecked = !clean && !leaked && claimed;
    tally->code = clean ? 0 : leaked ? leak_exit : tally->unchecked ? unchecked_exit : tally->code;
}

void fuzz_exit_releasing(void *context, pid_t thread, struct user_regs_struct *registers)
{
    struct fuzz_entries *entries = context;
    entries->tampered = entries->tampered || !fuzz_lsan_quiet(entries, thread);
    entries->injected = entries->exit_ready && fuzz_lsan_cleared(entries, thread) && fuzz_exit_injected(entries, thread, registers);
}
