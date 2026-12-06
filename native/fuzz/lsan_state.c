#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include <stdint.h>
#include <string.h>

enum { region_count_offset = 8, hook_slot_most = 16 };

static const char counter_symbol[] = "_ZN6__lsan15disable_counterE";
static const char hooks_symbol[] = "_ZN11__sanitizerL7MFHooksE";
static const char regions_symbol[] = "_ZZN6__lsanL20GetRootRegionsLockedEvE7regions";
static const char placeholder_symbol[] = "_ZZN6__lsanL20GetRootRegionsLockedEvE11placeholder";
static const char lock_symbol[] = "_ZN6__lsan13LockAllocatorEv";
static const char unlock_symbol[] = "_ZN6__lsan15UnlockAllocatorEv";
static const char each_chunk_symbol[] = "_ZN6__lsan12ForEachChunkEPFvmPvES0_";
static const char user_begin_symbol[] = "_ZN6__lsan12GetUserBeginEm";

static unsigned long rounded(unsigned long value, unsigned long alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

static bool tls_block(const struct fuzz_elf *elf, unsigned long *block)
{
    for (size_t i = 0; i < elf->header.e_phnum; i++) {
        Elf64_Phdr segment;
        bool read = fuzz_elf_copy(elf, (size_t)elf->header.e_phoff + i * sizeof segment, sizeof segment, &segment);
        if (read && segment.p_type == PT_TLS) {
            unsigned long alignment = segment.p_align > 0 ? (unsigned long)segment.p_align : 1;
            unsigned long first = (0 - ((unsigned long)segment.p_vaddr & (alignment - 1))) & (alignment - 1);
            *block = rounded((unsigned long)segment.p_memsz - first, alignment) + first;
            return true;
        }
    }
    return false;
}

static bool runtime_found(const struct fuzz_elf *elf, struct fuzz_lsan *lsan)
{
    bool locks = fuzz_elf_symbol(elf, lock_symbol, &lsan->lock) && fuzz_elf_symbol(elf, unlock_symbol, &lsan->unlock);
    return locks && fuzz_elf_symbol(elf, each_chunk_symbol, &lsan->each_chunk) && fuzz_elf_symbol(elf, user_begin_symbol, &lsan->user_begin);
}

bool fuzz_lsan_find(const struct fuzz_elf *elf, struct fuzz_code *code)
{
    struct fuzz_lsan *lsan = &code->lsan;
    memset(lsan, 0, sizeof *lsan);
    bool counter = fuzz_elf_object(elf, counter_symbol, STT_TLS, &lsan->counter) && tls_block(elf, &lsan->tls_block);
    bool hooks = fuzz_elf_object(elf, hooks_symbol, STT_OBJECT, &lsan->hooks) && lsan->hooks.size <= hook_slot_most * sizeof(unsigned long);
    bool regions = fuzz_elf_object(elf, regions_symbol, STT_OBJECT, &lsan->regions);
    bool placeholder = fuzz_elf_object(elf, placeholder_symbol, STT_OBJECT, &lsan->placeholder);
    return counter && hooks && regions && placeholder && runtime_found(elf, lsan);
}

void fuzz_lsan_seen(void *context, pid_t thread, unsigned long thread_base)
{
    struct fuzz_entries *entries = context;
    size_t index = 0;
    while (index < entries->base_count && entries->bases[index].thread != thread) {
        index++;
    }
    if (index == fuzz_thread_most) {
        entries->failed = true;
        return;
    }
    entries->base_count += index == entries->base_count ? 1 : 0;
    entries->bases[index] = (struct fuzz_thread_base){thread, thread_base};
}

void fuzz_lsan_gone(void *context, pid_t thread)
{
    struct fuzz_entries *entries = context;
    for (size_t i = 0; i < entries->base_count; i++) {
        if (entries->bases[i].thread == thread) {
            entries->bases[i] = entries->bases[--entries->base_count];
            return;
        }
    }
}

static bool counters_clear(const struct fuzz_entries *entries, pid_t thread)
{
    const struct fuzz_lsan *lsan = &entries->code->lsan;
    bool clear = true;
    for (size_t i = 0; i < entries->base_count && clear; i++) {
        int32_t counter = 0;
        bool own = entries->bases[i].thread == thread;
        unsigned long address = entries->bases[i].base - lsan->tls_block + lsan->counter.address;
        bool read = fuzz_bytes_read(thread, address, &counter, sizeof counter);
        clear = read ? counter == (own ? entries->lsan_depth : 0) : !own;
    }
    return clear;
}

static bool hooks_clear(const struct fuzz_entries *entries, pid_t thread)
{
    unsigned long slots[hook_slot_most];
    const struct fuzz_span *hooks = &entries->code->lsan.hooks;
    bool clear = fuzz_bytes_read(thread, entries->base + hooks->address, slots, hooks->size);
    for (size_t i = 0; clear && i < hooks->size / sizeof slots[0]; i++) {
        const struct fuzz_function *hook = slots[i] >= entries->base ? fuzz_function_at(entries->code, slots[i] - entries->base) : NULL;
        bool libfuzzer = hook != NULL && hook->address == slots[i] - entries->base && (hook->owners & fuzz_owner_fuzzer) != 0;
        clear = slots[i] == 0 || libfuzzer;
    }
    return clear;
}

static bool regions_clear(const struct fuzz_entries *entries, pid_t thread)
{
    const struct fuzz_lsan *lsan = &entries->code->lsan;
    unsigned long placeholder = entries->base + lsan->placeholder.address;
    unsigned long pointer = 0;
    uint32_t count = 0;
    bool read = fuzz_bytes_read(thread, entries->base + lsan->regions.address, &pointer, sizeof pointer) &&
                fuzz_bytes_read(thread, placeholder + region_count_offset, &count, sizeof count);
    return read && (pointer == 0 || pointer == placeholder) && count == 0;
}

bool fuzz_lsan_quiet(const struct fuzz_entries *entries, pid_t thread)
{
    return counters_clear(entries, thread) && hooks_clear(entries, thread) && regions_clear(entries, thread);
}

static bool counter_zeroed(pid_t thread, unsigned long address)
{
    unsigned long word = 0;
    if (!fuzz_word_read(thread, address, &word)) {
        return false;
    }
    int32_t zero = 0;
    memcpy(&word, &zero, sizeof zero);
    return fuzz_word_write(thread, address, word);
}

bool fuzz_lsan_cleared(const struct fuzz_entries *entries, pid_t thread)
{
    const struct fuzz_lsan *lsan = &entries->code->lsan;
    bool cleared = fuzz_word_write(thread, entries->base + lsan->regions.address, 0);
    for (size_t i = 0; cleared && i < entries->base_count; i++) {
        cleared = counter_zeroed(thread, entries->bases[i].base - lsan->tls_block + lsan->counter.address);
    }
    return cleared;
}
