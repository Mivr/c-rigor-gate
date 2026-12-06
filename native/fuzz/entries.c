#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include "file_io.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

enum {
    tree_after_ms = 1000,
    tree_factor = 2,
    trap_byte = 0xcc,
    byte_bits = 8,
    word_bytes = 8,
    mark_bytes = 4,
    move_bytes = 3,
    milliseconds = 1000,
    nanoseconds_per_millisecond = 1000000,
    name_bytes = 32,
    fuzzer_runs_word = 5,
    fuzzer_option_word = 26
};

static const size_t unit_most = 16777216;
static const unsigned long long low_word = 0xffffffffULL;

static long clock_ms(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long)time.tv_sec * milliseconds + time.tv_nsec / nanoseconds_per_millisecond;
}

bool fuzz_plant(pid_t process, unsigned long address, struct fuzz_planted *planted)
{
    unsigned long word_at = address & ~(unsigned long)(word_bytes - 1);
    unsigned shift = (unsigned)(address - word_at) * byte_bits;
    planted->address = word_at;
    if (!fuzz_word_read(process, word_at, &planted->original)) {
        return false;
    }
    planted->trapped = (planted->original & ~(0xffUL << shift)) | ((unsigned long)trap_byte << shift);
    return fuzz_word_write(process, word_at, planted->trapped);
}

enum fuzz_entry_form fuzz_form_of(pid_t process, unsigned long address)
{
    static const unsigned char frame_push = 0x55;
    static const unsigned char branch_mark[] = {0xf3, 0x0f, 0x1e, 0xfa};
    unsigned char first[sizeof branch_mark];
    if (!fuzz_bytes_read(process, address, first, sizeof first)) {
        return fuzz_entry_step;
    }
    if (first[0] == frame_push) {
        return fuzz_entry_frame;
    }
    return memcmp(first, branch_mark, sizeof branch_mark) == 0 ? fuzz_entry_mark : fuzz_entry_step;
}

static bool entries_placed(void *context, pid_t process)
{
    struct fuzz_entries *entries = context;
    unsigned long start = fuzz_mapped_start(process, entries->setup->binary_real);
    entries->base = start - entries->code->floor;
    entries->form = start != 0 ? fuzz_form_of(process, entries->base + entries->code->entry.address) : fuzz_entry_step;
    bool planted = start != 0 && fuzz_plant(process, entries->base + entries->code->entry.address, &entries->entry);
    planted = planted && fuzz_plant(process, entries->base + entries->code->finish.address, &entries->finish);
    planted = planted && fuzz_plant(process, entries->base + entries->code->leak_check.address, &entries->leak_check);
    return planted && fuzz_controls_planted(entries, process);
}

static bool inside(const struct fuzz_entries *entries, const struct fuzz_span *span, unsigned long address)
{
    unsigned long start = entries->base + span->address;
    return address >= start && address - start < span->size;
}

static bool called_by_runner(const struct fuzz_entries *entries, pid_t thread, const struct user_regs_struct *registers)
{
    unsigned long back = 0;
    return fuzz_word_read(thread, (unsigned long)registers->rsp, &back) && inside(entries, &entries->code->caller, back);
}

static bool restored(pid_t thread, const struct fuzz_planted *planted)
{
    return fuzz_word_write(thread, planted->address, planted->original);
}

static void copy_unit(struct fuzz_entries *entries, pid_t thread, const struct user_regs_struct *registers)
{
    size_t size = (size_t)registers->rsi;
    entries->unit_ms = clock_ms();
    entries->unit_known = false;
    if (size > unit_most) {
        return;
    }
    if (size > entries->unit_capacity) {
        entries->unit_capacity = size * 2;
        entries->unit = arena_allocate(entries->setup->arena, entries->unit_capacity);
    }
    entries->unit_known = fuzz_bytes_read(thread, (unsigned long)registers->rdi, entries->unit, size);
    entries->unit_length = size;
}

enum fuzz_trap fuzz_past_trap(struct fuzz_entries *entries, pid_t thread, struct fuzz_trap_site site, struct user_regs_struct *registers)
{
    registers->rip = site.address;
    if (entries->released) {
        return fuzz_trap_resume;
    }
    if (site.form == fuzz_entry_frame) {
        unsigned long top = (unsigned long)registers->rsp - word_bytes;
        entries->failed = !fuzz_word_write(thread, top, (unsigned long)registers->rbp) || entries->failed;
        registers->rsp = top;
        registers->rip = site.address + 1;
        return fuzz_trap_resume;
    }
    if (site.form == fuzz_entry_mark) {
        registers->rip = site.address + mark_bytes;
        return fuzz_trap_resume;
    }
    entries->stepping = site.planted;
    entries->failed = !restored(thread, site.planted) || entries->failed;
    return fuzz_trap_step;
}

static enum fuzz_trap past_entry(struct fuzz_entries *entries, pid_t thread, unsigned long address, struct user_regs_struct *registers)
{
    struct fuzz_trap_site site = {&entries->entry, entries->form, address};
    return fuzz_past_trap(entries, thread, site, registers);
}

static bool keeps_result(pid_t thread, unsigned long address)
{
    static const unsigned char move_to_r13[] = {0x41, 0x89, 0xc5};
    unsigned char first[sizeof move_to_r13];
    return fuzz_bytes_read(thread, address, first, sizeof first) && memcmp(first, move_to_r13, sizeof first) == 0;
}

static bool return_site_planted(struct fuzz_entries *entries, pid_t thread, const struct user_regs_struct *registers)
{
    unsigned long back = 0;
    if (!fuzz_word_read(thread, (unsigned long)registers->rsp, &back)) {
        return false;
    }
    if (entries->back_planted) {
        return back == entries->back_site_address;
    }
    entries->back_site_address = back;
    entries->back_moves = keeps_result(thread, back);
    entries->back_planted = fuzz_plant(thread, back, &entries->back_site);
    return entries->back_planted;
}

static bool foreign_entry(struct fuzz_entries *entries, pid_t thread, const struct user_regs_struct *registers)
{
    bool other_thread = entries->fuzz_thread != 0 && thread != entries->fuzz_thread;
    if (entries->open || other_thread || !called_by_runner(entries, thread, registers)) {
        return true;
    }
    bool chained = fuzz_chain_holds(entries, thread, (unsigned long)registers->rbp);
    return !chained || !fuzz_controls_quiet(entries, entries->runner_caller) || !fuzz_lsan_quiet(entries, thread);
}

static enum fuzz_trap on_entry(struct fuzz_entries *entries, pid_t thread, unsigned long address, struct user_regs_struct *registers)
{
    if (entries->released) {
        return past_entry(entries, thread, address, registers);
    }
    if (foreign_entry(entries, thread, registers)) {
        entries->tampered = true;
        return past_entry(entries, thread, address, registers);
    }
    entries->failed = !return_site_planted(entries, thread, registers) || entries->failed;
    entries->fuzz_thread = thread;
    entries->open = true;
    entries->counted++;
    copy_unit(entries, thread, registers);
    return past_entry(entries, thread, address, registers);
}

static enum fuzz_trap on_return(struct fuzz_entries *entries, pid_t thread, unsigned long address, struct user_regs_struct *registers)
{
    registers->rip = address;
    if (entries->released) {
        return fuzz_trap_resume;
    }
    entries->open = entries->open && thread != entries->fuzz_thread;
    if (entries->back_moves) {
        registers->r13 = registers->rax & low_word;
        registers->rip = address + move_bytes;
        return fuzz_trap_resume;
    }
    entries->stepping = &entries->back_site;
    entries->failed = !restored(thread, &entries->back_site) || entries->failed;
    return fuzz_trap_step;
}

static bool fuzzer_counted(struct fuzz_entries *entries, pid_t thread)
{
    unsigned long fuzzer = 0;
    unsigned long option = 0;
    bool read = fuzz_word_read(thread, entries->base + entries->code->fuzzer.address, &fuzzer) && fuzzer != 0;
    read = read && fuzz_word_read(thread, fuzzer + fuzzer_runs_word * word_bytes, &entries->fuzzer_runs);
    read = read && fuzz_word_read(thread, fuzzer + fuzzer_option_word * word_bytes, &option);
    return read && option == entries->setup->runs;
}

static enum fuzz_trap on_finish(struct fuzz_entries *entries, pid_t thread, struct user_regs_struct *registers)
{
    registers->rip = entries->base + entries->code->finish.address;
    entries->fuzzer_read = fuzzer_counted(entries, thread);
    bool all = restored(thread, &entries->entry) && restored(thread, &entries->finish) && restored(thread, &entries->leak_check);
    all = all && (!entries->back_planted || restored(thread, &entries->back_site));
    all = all && fuzz_controls_restored(entries, thread);
    entries->exit_ready = all;
    entries->failed = !all || entries->failed;
    entries->released = true;
    entries->released_ms = clock_ms();
    return fuzz_trap_release;
}

static bool same_as_kept(const struct fuzz_entries *entries)
{
    for (size_t i = 0; i < entries->leaks; i++) {
        struct text kept = {"", 0};
        bool read = file_try_read(entries->setup->arena, entries->leak_paths[i], &kept) == 0;
        if (read && kept.length == entries->unit_length && memcmp(kept.bytes, entries->unit, kept.length) == 0) {
            return true;
        }
    }
    return false;
}

static void keep_leak_unit(struct fuzz_entries *entries)
{
    if (!entries->unit_known || entries->leaks >= fuzz_leak_units || same_as_kept(entries)) {
        return;
    }
    char name[name_bytes];
    snprintf(name, sizeof name, "leak-unit-%zu", entries->leaks);
    const char *path = fuzz_path(entries->setup->arena, entries->setup->work, name);
    if (fuzz_write(path, (struct text){entries->unit, entries->unit_length})) {
        entries->leak_paths[entries->leaks++] = path;
    }
}

static enum fuzz_trap on_leak_check(struct fuzz_entries *entries, pid_t thread, struct user_regs_struct *registers)
{
    unsigned long back = 0;
    if (!fuzz_word_read(thread, (unsigned long)registers->rsp, &back)) {
        entries->failed = true;
        return fuzz_trap_foreign;
    }
    keep_leak_unit(entries);
    registers->rax = 0;
    registers->rip = back;
    registers->rsp += word_bytes;
    return fuzz_trap_resume;
}

static enum fuzz_trap rewound(unsigned long address, struct user_regs_struct *registers, enum fuzz_trap action)
{
    registers->rip = address;
    return action;
}

static enum fuzz_trap entries_trapped(void *context, pid_t thread, struct user_regs_struct *registers)
{
    struct fuzz_entries *entries = context;
    unsigned long address = (unsigned long)registers->rip - 1;
    if (address == entries->base + entries->code->entry.address) {
        return on_entry(entries, thread, address, registers);
    }
    if (entries->back_planted && address == entries->back_site_address) {
        return on_return(entries, thread, address, registers);
    }
    if (address == entries->base + entries->code->finish.address) {
        return entries->released ? rewound(address, registers, fuzz_trap_resume) : on_finish(entries, thread, registers);
    }
    if (address != entries->base + entries->code->leak_check.address) {
        return fuzz_control_trapped(entries, thread, address, registers);
    }
    return entries->released ? rewound(address, registers, fuzz_trap_resume) : on_leak_check(entries, thread, registers);
}

static void entries_stepped(void *context, pid_t thread, const struct user_regs_struct *registers, bool executed)
{
    struct fuzz_entries *entries = context;
    if (entries->released) {
        return;
    }
    const struct fuzz_planted *planted = entries->stepping != NULL ? entries->stepping : &entries->entry;
    entries->failed = !fuzz_word_write(thread, planted->address, planted->trapped) || entries->failed;
    if (!executed && planted == &entries->entry && thread == entries->fuzz_thread && entries->open && entries->counted > 0) {
        entries->counted--;
        entries->open = false;
    }
    (void)registers;
}

static long hang_tree_own(struct fuzz_entries *entries, pid_t child, long open_ms)
{
    if (open_ms < tree_after_ms) {
        return 0;
    }
    long tree = isolate_tree_cpu_ms(child);
    if (entries->hang_tree_ms < 0) {
        entries->hang_tree_ms = tree;
    }
    return (tree - entries->hang_tree_ms) / tree_factor;
}

static void hang_watch(struct fuzz_entries *entries, pid_t child)
{
    long now = clock_ms();
    long waited = fuzz_longest_wait_ms(child);
    if (!entries->open || entries->counted != entries->hang_counted || entries->hang_since_ms == 0) {
        entries->hang_counted = entries->counted;
        entries->hang_since_ms = now;
        entries->hang_wait_ms = waited;
        entries->hang_tree_ms = -1;
        return;
    }
    long waited_own = now - entries->hang_since_ms - (waited - entries->hang_wait_ms);
    long tree_own = hang_tree_own(entries, child, now - entries->hang_since_ms);
    entries->hang_own_ms = waited_own > tree_own ? waited_own : tree_own;
    entries->hung = entries->hang_limit_ms > 0 && entries->hang_own_ms >= entries->hang_limit_ms;
}

static bool entries_ticked(void *context, pid_t child)
{
    struct fuzz_entries *entries = context;
    if (!entries->released) {
        hang_watch(entries, child);
    }
    entries->lingered = entries->released && clock_ms() - entries->released_ms > entries->setup->release_ms;
    return !entries->lingered && !entries->tampered && !entries->hung;
}

struct fuzz_count fuzz_entries_count(const struct fuzz_entries *entries)
{
    unsigned long lower = entries->fuzzer_runs < entries->counted ? entries->fuzzer_runs : entries->counted;
    return (struct fuzz_count){entries->released && !entries->lingered, entries->fuzzer_read ? lower : 0};
}

void fuzz_entries_hooks(struct fuzz_entries *entries, struct fuzz_trace_hooks *hooks)
{
    hooks->context = entries;
    hooks->placed = entries_placed;
    hooks->trapped = entries_trapped;
    hooks->stepped = entries_stepped;
    hooks->ticked = entries_ticked;
    hooks->seen = fuzz_lsan_seen;
    hooks->gone = fuzz_lsan_gone;
    hooks->parting = fuzz_exit_parting;
    hooks->releasing = fuzz_exit_releasing;
}
