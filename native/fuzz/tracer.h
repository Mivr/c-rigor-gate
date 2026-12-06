#ifndef RIGOR_FUZZ_TRACER_H
#define RIGOR_FUZZ_TRACER_H

#include "supervise.h"

#include <elf.h>
#include <sys/user.h>

enum { fuzz_leak_units = 8, fuzz_control_most = 12, fuzz_thread_most = 64 };

enum fuzz_owner { fuzz_owner_fuzzer = 1, fuzz_owner_runtime = 2, fuzz_owner_main = 4 };

enum fuzz_control_kind { fuzz_control_fixed, fuzz_control_off, fuzz_control_on };

struct fuzz_elf {
    struct text file;
    Elf64_Ehdr header;
};

struct fuzz_span {
    unsigned long address;
    unsigned long size;
};

struct fuzz_lsan {
    struct fuzz_span counter;
    unsigned long tls_block;
    struct fuzz_span hooks;
    struct fuzz_span regions;
    struct fuzz_span placeholder;
    struct fuzz_span lock;
    struct fuzz_span unlock;
    struct fuzz_span each_chunk;
    struct fuzz_span user_begin;
};

struct fuzz_thread_base {
    pid_t thread;
    unsigned long base;
};

struct fuzz_function {
    unsigned long address;
    unsigned long size;
    const char *name;
    unsigned owners;
};

struct fuzz_code {
    unsigned long floor;
    unsigned long ceiling;
    struct fuzz_elf elf;
    struct fuzz_function *functions;
    size_t function_count;
    struct fuzz_span entry;
    struct fuzz_span caller;
    struct fuzz_span finish;
    struct fuzz_span fuzzer;
    struct fuzz_span leak_check;
    struct fuzz_span leak_runner;
    struct fuzz_span controls[fuzz_control_most];
    enum fuzz_control_kind control_kinds[fuzz_control_most];
    size_t control_count;
    struct fuzz_lsan lsan;
};

enum fuzz_trap { fuzz_trap_foreign, fuzz_trap_resume, fuzz_trap_step, fuzz_trap_release };

enum fuzz_entry_form { fuzz_entry_step, fuzz_entry_frame, fuzz_entry_mark };

struct fuzz_trace_hooks {
    void *context;
    bool (*placed)(void *context, pid_t process);
    enum fuzz_trap (*trapped)(void *context, pid_t thread, struct user_regs_struct *registers);
    void (*stepped)(void *context, pid_t thread, const struct user_regs_struct *registers, bool executed);
    bool (*ticked)(void *context, pid_t child);
    void (*seen)(void *context, pid_t thread, unsigned long thread_base);
    void (*gone)(void *context, pid_t thread);
    void (*parting)(void *context, pid_t thread, struct user_regs_struct *registers);
    void (*releasing)(void *context, pid_t thread, struct user_regs_struct *registers);
};

struct fuzz_planted {
    unsigned long address;
    unsigned long original;
    unsigned long trapped;
};

struct fuzz_trap_site {
    const struct fuzz_planted *planted;
    enum fuzz_entry_form form;
    unsigned long address;
};

struct fuzz_entries {
    const struct fuzz_setup *setup;
    const struct fuzz_code *code;
    unsigned long base;
    enum fuzz_entry_form form;
    struct fuzz_planted entry;
    struct fuzz_planted finish;
    struct fuzz_planted leak_check;
    struct fuzz_planted back_site;
    unsigned long back_site_address;
    bool back_planted;
    bool back_moves;
    const struct fuzz_planted *stepping;
    pid_t fuzz_thread;
    bool open;
    bool tampered;
    unsigned long outer_frame;
    unsigned long runner_caller;
    struct fuzz_planted controls[fuzz_control_most];
    enum fuzz_entry_form control_forms[fuzz_control_most];
    long lsan_depth;
    bool exit_ready;
    struct fuzz_thread_base bases[fuzz_thread_most];
    size_t base_count;
    bool injected;
    unsigned long counted;
    unsigned long fuzzer_runs;
    bool fuzzer_read;
    char *unit;
    size_t unit_capacity;
    size_t unit_length;
    bool unit_known;
    long unit_ms;
    bool released;
    long released_ms;
    bool lingered;
    long hang_limit_ms;
    unsigned long hang_counted;
    long hang_since_ms;
    long hang_wait_ms;
    long hang_own_ms;
    long hang_tree_ms;
    bool hung;
    size_t leaks;
    const char *leak_paths[fuzz_leak_units];
    bool failed;
};

bool fuzz_elf_open(struct arena *arena, const char *path, struct fuzz_elf *elf);
bool fuzz_elf_copy(const struct fuzz_elf *elf, size_t offset, size_t size, void *into);
bool fuzz_elf_section(const struct fuzz_elf *elf, size_t index, Elf64_Shdr *section);
bool fuzz_elf_named(const struct fuzz_elf *elf, const char *name, Elf64_Shdr *section);
bool fuzz_elf_symbol(const struct fuzz_elf *elf, const char *name, struct fuzz_span *span);
bool fuzz_elf_object(const struct fuzz_elf *elf, const char *name, unsigned type, struct fuzz_span *span);
unsigned long fuzz_elf_load_floor(const struct fuzz_elf *elf);
unsigned long fuzz_elf_load_ceiling(const struct fuzz_elf *elf);
bool fuzz_elf_code(const struct fuzz_elf *elf, unsigned long address, size_t size, void *into);
bool fuzz_functions_read(struct arena *arena, const struct fuzz_elf *elf, struct fuzz_code *code);
const struct fuzz_function *fuzz_function_at(const struct fuzz_code *code, unsigned long address);
bool fuzz_code_find(struct arena *arena, const char *binary, struct fuzz_code *code);
unsigned long fuzz_mapped_start(pid_t process, const char *binary);
bool fuzz_word_read(pid_t thread, unsigned long address, unsigned long *word);
bool fuzz_word_write(pid_t thread, unsigned long address, unsigned long word);
bool fuzz_bytes_read(pid_t thread, unsigned long address, void *into, size_t size);
bool fuzz_traced_run(const struct fuzz_setup *setup, const char *const *arguments, const struct fuzz_trace_hooks *hooks, struct fuzz_outcome *outcome);
bool fuzz_plant(pid_t process, unsigned long address, struct fuzz_planted *planted);
enum fuzz_entry_form fuzz_form_of(pid_t process, unsigned long address);
enum fuzz_trap fuzz_past_trap(struct fuzz_entries *entries, pid_t thread, struct fuzz_trap_site site, struct user_regs_struct *registers);
void fuzz_controls_find(const struct fuzz_elf *elf, struct fuzz_code *code);
bool fuzz_controls_planted(struct fuzz_entries *entries, pid_t process);
bool fuzz_controls_restored(const struct fuzz_entries *entries, pid_t thread);
enum fuzz_trap fuzz_control_trapped(struct fuzz_entries *entries, pid_t thread, unsigned long address, struct user_regs_struct *registers);
bool fuzz_controls_quiet(const struct fuzz_entries *entries, unsigned long runner_caller);
bool fuzz_chain_holds(struct fuzz_entries *entries, pid_t thread, unsigned long frame);
bool fuzz_lsan_find(const struct fuzz_elf *elf, struct fuzz_code *code);
void fuzz_lsan_seen(void *context, pid_t thread, unsigned long thread_base);
void fuzz_lsan_gone(void *context, pid_t thread);
bool fuzz_lsan_quiet(const struct fuzz_entries *entries, pid_t thread);
bool fuzz_lsan_cleared(const struct fuzz_entries *entries, pid_t thread);
bool fuzz_exit_injected(struct fuzz_entries *entries, pid_t thread, struct user_regs_struct *registers);
void fuzz_exit_parting(void *context, pid_t thread, struct user_regs_struct *registers);
void fuzz_exit_releasing(void *context, pid_t thread, struct user_regs_struct *registers);
void fuzz_exit_settle(const struct fuzz_entries *entries, struct fuzz_tally *tally);
void fuzz_entries_hooks(struct fuzz_entries *entries, struct fuzz_trace_hooks *hooks);
struct fuzz_count fuzz_entries_count(const struct fuzz_entries *entries);

#endif
