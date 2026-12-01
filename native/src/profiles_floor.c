#include "profiles.h"

#include "pycheck.h"
#include "utf8.h"

#include <string.h>

static const char *const syscall_symbols[] = {
    "open", "openat", "creat", "read", "write", "pread", "pwrite", "readv", "writev", "close", "lseek", "fsync",
    "fdatasync", "ftruncate", "fcntl", "flock", "ioctl", "dup", "dup2", "pipe", "rename", "renameat", "unlink",
    "unlinkat", "link", "linkat", "symlink", "mkdir", "rmdir", "stat", "fstat", "lstat", "__xstat", "__fxstat",
    "__lxstat", "opendir", "readdir", "closedir", "mmap", "munmap", "mprotect", "socket", "bind", "listen", "accept",
    "accept4", "connect", "send", "recv", "sendto", "recvfrom", "sendmsg", "recvmsg", "shutdown", "setsockopt",
    "getsockopt", "getsockname", "getpeername", "getaddrinfo", "freeaddrinfo", "poll", "ppoll", "select", "pselect",
    "epoll_create1", "epoll_ctl", "epoll_wait", "clock_gettime", "clock_nanosleep", "gettimeofday", "time",
    "nanosleep", "sleep", "usleep", "getrandom", "getenv", "getpid", "sysconf", "fopen", "fclose", "fread", "fwrite",
    "fflush", "fgets", "fputs", "fprintf", "printf", "puts", "putchar", "perror", "stdin", "stdout", "stderr"};
static const char *const concurrent_prefixes[] = {"pthread_", "thrd_", "mtx_", "cnd_"};
static const char *const builtin_prefixes[] = {"__atomic_", "__sync_", "__c11_atomic_"};
static const char *const ui_prefixes[] = {"lv_", "lvgl_"};
static const char *const ui_labels[] = {"gate//third_party/lvgl:lvgl"};
static const char *const writable_sections[] = {"data", "bss", "tls"};

struct prefix_list {
    const char *const *items;
    size_t count;
};

static bool has_prefix(struct text value, struct prefix_list prefixes)
{
    for (size_t i = 0; i < prefixes.count; i++) {
        if (text_starts_with(value, text_of(prefixes.items[i]))) {
            return true;
        }
    }
    return false;
}

static bool has_any_prefix(struct text value, const struct text_set *prefixes)
{
    for (size_t i = 0; i < prefixes->count; i++) {
        if (text_starts_with(value, prefixes->items[i])) {
            return true;
        }
    }
    return false;
}

static struct text_set union_of(struct arena *arena, const struct facts *facts, bool defined)
{
    size_t count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        count += defined ? facts->units[i].defined.count : facts->units[i].undefined.count;
    }
    struct text *items = arena_allocate(arena, (count + 1) * sizeof *items);
    count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        const struct text_set *part = defined ? &facts->units[i].defined : &facts->units[i].undefined;
        for (size_t j = 0; j < part->count; j++) {
            items[count++] = part->items[j];
        }
    }
    struct text_set all;
    text_set_build(arena, items, count, &all);
    return all;
}

static void add_reason(struct floor_reasons *reasons, const char *profile, struct text detail)
{
    static const char *const rules[][2] = {{"adapter", "F-adapter"}, {"concurrent", "F-concurrent"}, {"parser", "F-parser"},
                                           {"ui", "F-ui"}, {"wiring", "F-wiring"}};
    for (size_t i = 0; i < 5; i++) {
        if (strcmp(rules[i][0], profile) == 0) {
            struct floor_reason reason = {profile, rules[i][1], detail};
            reasons->items[reasons->count++] = reason;
        }
    }
}

struct floor_state {
    struct arena *arena;
    const struct floor_input *input;
    struct text_set undefined;
    struct floor_reasons *reasons;
};

static void adapter_reasons(struct floor_state *state)
{
    const struct text_set *prefixes = &state->input->third->prefixes;
    struct name_list syscalls = {syscall_symbols, sizeof syscall_symbols / sizeof syscall_symbols[0]};
    for (size_t i = 0; i < state->undefined.count; i++) {
        struct text symbol = state->undefined.items[i];
        if (pycheck_name_in(symbol, syscalls) || has_any_prefix(symbol, prefixes)) {
            add_reason(state->reasons, "adapter", symbol);
        }
    }
    const struct text_set *deps = &state->input->facts->deps;
    for (size_t i = 0; i < deps->count; i++) {
        if (text_set_has(&state->input->third->trusted, deps->items[i])) {
            add_reason(state->reasons, "adapter", deps->items[i]);
        }
    }
}

static void add_sorted(struct floor_state *state, const char *profile, struct text *found, size_t count)
{
    struct text_set unique;
    text_set_build(state->arena, found, count, &unique);
    for (size_t i = 0; i < unique.count; i++) {
        add_reason(state->reasons, profile, unique.items[i]);
    }
}

static size_t builtin_identifiers(const struct facts *facts, struct text *found)
{
    struct prefix_list builtins = {builtin_prefixes, 3};
    size_t count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        const struct fact_sites *sites = &facts->units[i].identifiers;
        for (size_t j = 0; j < sites->count; j++) {
            found[count] = sites->items[j].name;
            count += has_prefix(sites->items[j].name, builtins) ? 1 : 0;
        }
    }
    return count;
}

static void concurrent_reasons(struct floor_state *state)
{
    const struct facts *facts = state->input->facts;
    struct prefix_list symbols = {concurrent_prefixes, 4};
    size_t count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        count += facts->units[i].identifiers.count;
    }
    struct text *found = arena_allocate(state->arena, (state->undefined.count + count + 1) * sizeof *found);
    count = builtin_identifiers(facts, found);
    for (size_t i = 0; i < state->undefined.count; i++) {
        found[count] = state->undefined.items[i];
        count += has_prefix(state->undefined.items[i], symbols) ? 1 : 0;
    }
    add_sorted(state, "concurrent", found, count);
}

static void ui_reasons(struct floor_state *state)
{
    struct prefix_list prefixes = {ui_prefixes, 2};
    for (size_t i = 0; i < state->undefined.count; i++) {
        if (has_prefix(state->undefined.items[i], prefixes)) {
            add_reason(state->reasons, "ui", state->undefined.items[i]);
        }
    }
    const struct text_set *deps = &state->input->facts->deps;
    for (size_t i = 0; i < deps->count; i++) {
        if (pycheck_name_in(deps->items[i], (struct name_list){ui_labels, 1})) {
            add_reason(state->reasons, "ui", deps->items[i]);
        }
    }
}

static void wiring_reasons(struct floor_state *state)
{
    const struct facts *facts = state->input->facts;
    if (text_is(facts->kind, "c_test") || text_is(facts->kind, "c_fuzz")) {
        return;
    }
    size_t count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        count += facts->units[i].data_count;
    }
    struct text *found = arena_allocate(state->arena, (count + 1) * sizeof *found);
    count = 0;
    for (size_t i = 0; i < facts->unit_count; i++) {
        for (size_t j = 0; j < facts->units[i].data_count; j++) {
            const struct data_object *object = &facts->units[i].data[j];
            found[count] = object->name;
            count += pycheck_name_in(object->section, (struct name_list){writable_sections, 3}) ? 1 : 0;
        }
    }
    add_sorted(state, "wiring", found, count);
}

static void parser_reasons(struct floor_state *state)
{
    const struct structure *structure = state->input->structure;
    if (structure == NULL) {
        return;
    }
    struct text_set exported = union_of(state->arena, state->input->facts, true);
    size_t count = 0;
    for (size_t i = 0; i < structure->unit_count; i++) {
        count += structure->units[i].function_count;
    }
    struct text *found = arena_allocate(state->arena, (count + 1) * sizeof *found);
    count = 0;
    for (size_t i = 0; i < structure->unit_count; i++) {
        for (size_t j = 0; j < structure->units[i].function_count; j++) {
            const struct structure_function *function = &structure->units[i].functions[j];
            found[count] = function->name;
            bool typed = function->type != NULL && text_set_has(&exported, function->name);
            count += typed && profiles_byte_buffer(state->arena, *function->type) ? 1 : 0;
        }
    }
    add_sorted(state, "parser", found, count);
}

static size_t reason_bound(const struct floor_input *input, size_t undefined)
{
    size_t bound = undefined * 3 + input->facts->deps.count * 2 + 1;
    for (size_t i = 0; i < input->facts->unit_count; i++) {
        bound += input->facts->units[i].identifiers.count + input->facts->units[i].data_count;
    }
    for (size_t i = 0; input->structure != NULL && i < input->structure->unit_count; i++) {
        bound += input->structure->units[i].function_count;
    }
    return bound;
}

void profiles_floor(struct arena *arena, const struct floor_input *input, struct floor_reasons *reasons)
{
    struct floor_state state = {arena, input, union_of(arena, input->facts, false), reasons};
    reasons->count = 0;
    reasons->items = arena_allocate(arena, reason_bound(input, state.undefined.count) * sizeof *reasons->items);
    adapter_reasons(&state);
    concurrent_reasons(&state);
    parser_reasons(&state);
    ui_reasons(&state);
    wiring_reasons(&state);
}
