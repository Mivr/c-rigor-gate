#define _POSIX_C_SOURCE 200809L

#include "isolate_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

enum landlock_values {
    landlock_ask_version = 1,
    landlock_rule_beneath = 1,
    landlock_execute = 1 << 0,
    landlock_write_file = 1 << 1,
    landlock_read_file = 1 << 2,
    landlock_read_dir = 1 << 3,
    landlock_remove_dir = 1 << 4,
    landlock_remove_file = 1 << 5,
    landlock_make_char = 1 << 6,
    landlock_make_dir = 1 << 7,
    landlock_make_regular = 1 << 8,
    landlock_make_socket = 1 << 9,
    landlock_make_fifo = 1 << 10,
    landlock_make_block = 1 << 11,
    landlock_make_symlink = 1 << 12,
    landlock_refer = 1 << 13,
    landlock_truncate = 1 << 14,
    landlock_bind_tcp = 1 << 0,
    landlock_connect_tcp = 1 << 1,
    landlock_scope_abstract_unix = 1 << 0,
    landlock_scope_signal = 1 << 1,
    landlock_least_abi = 4,
    landlock_scoped_abi = 6,
};

static const uint64_t landlock_writes = landlock_write_file | landlock_remove_dir | landlock_remove_file | landlock_make_char | landlock_make_dir |
                                        landlock_make_regular | landlock_make_socket | landlock_make_fifo | landlock_make_block |
                                        landlock_make_symlink | landlock_refer | landlock_truncate;
static const uint64_t landlock_reads = landlock_read_file | landlock_read_dir;
static const uint64_t landlock_handled = landlock_writes | landlock_reads | landlock_execute;
static const uint64_t landlock_file_rights = landlock_execute | landlock_write_file | landlock_read_file | landlock_truncate;
static const uint64_t landlock_runtime = landlock_read_file | landlock_execute;

struct landlock_grant {
    const char *path;
    uint64_t access;
};

static const struct landlock_grant landlock_fixed_grants[] = {
    {"/dev/null", landlock_read_file | landlock_write_file | landlock_truncate},
    {"/dev/zero", landlock_read_file},
    {"/dev/urandom", landlock_read_file},
    {"/etc/ld.so.cache", landlock_read_file},
    {"/lib", landlock_runtime},
    {"/lib64", landlock_runtime},
    {"/usr/lib", landlock_runtime},
    {"/usr/lib64", landlock_runtime},
    {"/proc", landlock_reads},
    {"/sys/devices/system/cpu", landlock_reads},
};

struct landlock_ruleset {
    uint64_t handled_files;
    uint64_t handled_network;
    uint64_t scoped;
};

struct __attribute__((packed)) landlock_beneath {
    uint64_t allowed;
    int32_t parent;
};

static long landlock_abi(void)
{
    long abi = isolate_call(__NR_landlock_create_ruleset, 0L, 0L, landlock_ask_version);
    if (abi >= 0 && abi < landlock_least_abi) {
        errno = EOPNOTSUPP;
        return -1;
    }
    return abi;
}

static bool add_rule(long ruleset, int parent, uint64_t access)
{
    struct stat status;
    bool directory = fstat(parent, &status) == 0 && S_ISDIR(status.st_mode);
    struct landlock_beneath rule = {.allowed = directory ? access : access & landlock_file_rights, .parent = parent};
    return isolate_call(__NR_landlock_add_rule, ruleset, landlock_rule_beneath, (long)&rule) == 0;
}

static bool allow_path(long ruleset, const char *path, uint64_t access, bool optional)
{
    int parent = open(path, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    if (parent < 0) {
        return optional && errno == ENOENT;
    }
    bool added = add_rule(ruleset, parent, access);
    int saved = errno;
    close(parent);
    errno = saved;
    return added;
}

static bool allow_fixed(long ruleset)
{
    size_t count = sizeof landlock_fixed_grants / sizeof landlock_fixed_grants[0];
    bool allowed = true;
    for (size_t i = 0; allowed && i < count; i++) {
        allowed = allow_path(ruleset, landlock_fixed_grants[i].path, landlock_fixed_grants[i].access, true);
    }
    return allowed;
}

static bool allow_plan(long ruleset, const struct isolate_plan *plan)
{
    bool allowed = allow_path(ruleset, plan->scratch, landlock_writes | landlock_reads, false) &&
                   allow_path(ruleset, plan->arguments[0], landlock_runtime, false) && allow_fixed(ruleset);
    for (size_t i = 0; allowed && plan->readable != NULL && plan->readable[i] != NULL; i++) {
        allowed = allow_path(ruleset, plan->readable[i], landlock_reads, false);
    }
    return allowed;
}

static long make_ruleset(long abi)
{
    struct landlock_ruleset attributes = {landlock_handled, landlock_bind_tcp | landlock_connect_tcp, 0};
    size_t size = offsetof(struct landlock_ruleset, scoped);
    if (abi >= landlock_scoped_abi) {
        attributes.scoped = landlock_scope_abstract_unix | landlock_scope_signal;
        size = sizeof attributes;
    }
    return isolate_call(__NR_landlock_create_ruleset, (long)&attributes, (long)size, 0L);
}

bool isolate_landlock_restrict(const struct isolate_plan *plan)
{
    long abi = landlock_abi();
    long ruleset = abi < 0 ? -1 : make_ruleset(abi);
    if (ruleset < 0) {
        return false;
    }
    bool restricted = allow_plan(ruleset, plan) && prctl(PR_SET_NO_NEW_PRIVS, 1L, 0L, 0L, 0L) == 0 &&
                      isolate_call(__NR_landlock_restrict_self, ruleset, 0L, 0L) == 0;
    int saved = errno;
    close((int)ruleset);
    errno = saved;
    return restricted;
}
