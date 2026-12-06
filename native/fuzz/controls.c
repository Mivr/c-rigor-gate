#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

struct control_name {
    const char *name;
    enum fuzz_control_kind kind;
};

static const struct control_name control_names[] = {
    {"__lsan_disable", fuzz_control_off},
    {"__lsan_enable", fuzz_control_on},
    {"__lsan_ignore_object", fuzz_control_fixed},
    {"__lsan_register_root_region", fuzz_control_fixed},
    {"__lsan_unregister_root_region", fuzz_control_fixed},
    {"__sanitizer_install_malloc_and_free_hooks", fuzz_control_fixed},
    {"__sanitizer_set_death_callback", fuzz_control_fixed},
    {"__asan_set_death_callback", fuzz_control_fixed},
    {"__asan_set_error_report_callback", fuzz_control_fixed},
    {"__sanitizer_set_report_path", fuzz_control_fixed},
    {"__sanitizer_set_report_fd", fuzz_control_fixed},
};

static const char leak_runner_symbol[] = "_ZN6fuzzer6Fuzzer23TryDetectingAMemoryLeakEPKhmb";

void fuzz_controls_find(const struct fuzz_elf *elf, struct fuzz_code *code)
{
    code->control_count = 0;
    for (size_t i = 0; i < sizeof control_names / sizeof control_names[0] && code->control_count < fuzz_control_most; i++) {
        if (fuzz_elf_symbol(elf, control_names[i].name, &code->controls[code->control_count])) {
            code->control_kinds[code->control_count++] = control_names[i].kind;
        }
    }
    if (!fuzz_elf_symbol(elf, leak_runner_symbol, &code->leak_runner)) {
        code->leak_runner = (struct fuzz_span){0, 0};
    }
}

bool fuzz_controls_planted(struct fuzz_entries *entries, pid_t process)
{
    bool planted = true;
    for (size_t i = 0; i < entries->code->control_count && planted; i++) {
        unsigned long address = entries->base + entries->code->controls[i].address;
        entries->control_forms[i] = fuzz_form_of(process, address);
        planted = fuzz_plant(process, address, &entries->controls[i]);
    }
    return planted;
}

bool fuzz_controls_restored(const struct fuzz_entries *entries, pid_t thread)
{
    bool all = true;
    for (size_t i = 0; i < entries->code->control_count; i++) {
        all = fuzz_word_write(thread, entries->controls[i].address, entries->controls[i].original) && all;
    }
    return all;
}

static bool control_allowed(const struct fuzz_entries *entries, enum fuzz_control_kind kind, unsigned long back)
{
    const struct fuzz_function *caller = back >= entries->base ? fuzz_function_at(entries->code, back - entries->base) : NULL;
    if (caller == NULL) {
        return false;
    }
    if ((caller->owners & fuzz_owner_runtime) != 0) {
        return true;
    }
    if (kind == fuzz_control_fixed) {
        return (caller->owners & fuzz_owner_fuzzer) != 0;
    }
    return entries->code->leak_runner.size > 0 && caller->address == entries->code->leak_runner.address;
}

static enum fuzz_trap control_met(struct fuzz_entries *entries, pid_t thread, size_t index, struct user_regs_struct *registers)
{
    unsigned long address = entries->base + entries->code->controls[index].address;
    enum fuzz_control_kind kind = entries->code->control_kinds[index];
    unsigned long back = 0;
    if (!fuzz_word_read(thread, (unsigned long)registers->rsp, &back)) {
        entries->failed = true;
    } else if (!control_allowed(entries, kind, back)) {
        entries->tampered = true;
    }
    entries->lsan_depth += kind == fuzz_control_off ? 1 : 0;
    entries->lsan_depth -= kind == fuzz_control_on ? 1 : 0;
    entries->tampered = entries->tampered || entries->lsan_depth < 0;
    struct fuzz_trap_site site = {&entries->controls[index], entries->control_forms[index], address};
    return fuzz_past_trap(entries, thread, site, registers);
}

enum fuzz_trap fuzz_control_trapped(struct fuzz_entries *entries, pid_t thread, unsigned long address, struct user_regs_struct *registers)
{
    for (size_t i = 0; i < entries->code->control_count; i++) {
        if (address == entries->base + entries->code->controls[i].address) {
            registers->rip = address;
            return entries->released ? fuzz_trap_resume : control_met(entries, thread, i, registers);
        }
    }
    return fuzz_trap_foreign;
}

bool fuzz_controls_quiet(const struct fuzz_entries *entries, unsigned long runner_caller)
{
    bool leak_run = entries->code->leak_runner.size > 0 && runner_caller == entries->code->leak_runner.address;
    return entries->lsan_depth <= (leak_run ? 1 : 0);
}
