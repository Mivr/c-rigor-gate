#ifndef RIGOR_FUZZ_TRACER_H
#define RIGOR_FUZZ_TRACER_H

#include "supervise.h"

#include <elf.h>
#include <sys/user.h>

enum { fuzz_leak_units = 8 };

struct fuzz_elf {
    struct text file;
    Elf64_Ehdr header;
};

struct fuzz_span {
    unsigned long address;
    unsigned long size;
};

struct fuzz_code {
    unsigned long floor;
    struct fuzz_span entry;
    struct fuzz_span caller;
    struct fuzz_span finish;
    struct fuzz_span leak_check;
};

enum fuzz_trap { fuzz_trap_foreign, fuzz_trap_resume, fuzz_trap_step, fuzz_trap_release };

enum fuzz_entry_form { fuzz_entry_step, fuzz_entry_frame, fuzz_entry_mark };

struct fuzz_trace_hooks {
    void *context;
    bool (*placed)(void *context, pid_t process);
    enum fuzz_trap (*trapped)(void *context, pid_t thread, struct user_regs_struct *registers);
    void (*stepped)(void *context, pid_t thread, const struct user_regs_struct *registers, bool executed);
    bool (*ticked)(void *context, pid_t child);
};

struct fuzz_planted {
    unsigned long address;
    unsigned long original;
    unsigned long trapped;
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
    unsigned long counted;
    char *unit;
    size_t unit_capacity;
    size_t unit_length;
    bool unit_known;
    long unit_ms;
    bool released;
    long released_ms;
    bool lingered;
    size_t leaks;
    const char *leak_paths[fuzz_leak_units];
    bool failed;
};

bool fuzz_elf_open(struct arena *arena, const char *path, struct fuzz_elf *elf);
bool fuzz_elf_copy(const struct fuzz_elf *elf, size_t offset, size_t size, void *into);
bool fuzz_elf_section(const struct fuzz_elf *elf, size_t index, Elf64_Shdr *section);
bool fuzz_elf_named(const struct fuzz_elf *elf, const char *name, Elf64_Shdr *section);
bool fuzz_elf_symbol(const struct fuzz_elf *elf, const char *name, struct fuzz_span *span);
unsigned long fuzz_elf_load_floor(const struct fuzz_elf *elf);
bool fuzz_code_find(struct arena *arena, const char *binary, struct fuzz_code *code);
unsigned long fuzz_mapped_start(pid_t process, const char *binary);
bool fuzz_word_read(pid_t thread, unsigned long address, unsigned long *word);
bool fuzz_word_write(pid_t thread, unsigned long address, unsigned long word);
bool fuzz_bytes_read(pid_t thread, unsigned long address, void *into, size_t size);
bool fuzz_traced_run(const struct fuzz_setup *setup, const char *const *arguments, const struct fuzz_trace_hooks *hooks, struct fuzz_outcome *outcome);
void fuzz_entries_hooks(struct fuzz_entries *entries, struct fuzz_trace_hooks *hooks);

#endif
