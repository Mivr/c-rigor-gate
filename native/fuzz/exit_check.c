#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include <string.h>

enum {
    stub_bytes = 40,
    stub_words = stub_bytes / 8,
    call_offset = 2,
    part_offset = 24,
    red_zone = 512,
    stack_alignment = 16,
    exit_checked = 99,
    leak_exit = 23,
    unchecked_exit = 71
};

static const unsigned char stub_template[stub_bytes] = {
    0x48, 0xb8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xd0, 0x89, 0xc7, 0x83, 0xc7, exit_checked, 0xb8, 0xe7, 0x00,
    0x00, 0x00, 0x0f, 0x05, 0x31, 0xff, 0xb8, 0x3c, 0x00, 0x00, 0x00, 0x0f, 0x05, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc};

static unsigned long stub_place(const struct fuzz_entries *entries)
{
    return entries->base + entries->code->caller.address;
}

bool fuzz_exit_injected(struct fuzz_entries *entries, pid_t thread, struct user_regs_struct *registers)
{
    unsigned char stub[stub_bytes];
    unsigned long check = entries->base + entries->code->leak_check.address;
    unsigned long place = stub_place(entries);
    bool written = entries->code->caller.size >= stub_bytes;
    memcpy(stub, stub_template, sizeof stub);
    memcpy(stub + call_offset, &check, sizeof check);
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
