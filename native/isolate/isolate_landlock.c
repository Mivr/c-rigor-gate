#define _POSIX_C_SOURCE 200809L

#include "isolate_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

enum landlock_values {
    landlock_ask_version = 1,
    landlock_rule_beneath = 1,
    landlock_write_file = 1 << 1,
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

static bool allow_beneath(long ruleset, const char *path, uint64_t access, int kind)
{
    struct landlock_beneath rule = {.allowed = access, .parent = open(path, kind | O_CLOEXEC)};
    if (rule.parent < 0) {
        return false;
    }
    long added = isolate_call(__NR_landlock_add_rule, ruleset, landlock_rule_beneath, (long)&rule);
    int saved = errno;
    close(rule.parent);
    errno = saved;
    return added == 0;
}

static long make_ruleset(long abi)
{
    struct landlock_ruleset attributes = {landlock_writes, landlock_bind_tcp | landlock_connect_tcp, 0};
    size_t size = offsetof(struct landlock_ruleset, scoped);
    if (abi >= landlock_scoped_abi) {
        attributes.scoped = landlock_scope_abstract_unix | landlock_scope_signal;
        size = sizeof attributes;
    }
    return isolate_call(__NR_landlock_create_ruleset, (long)&attributes, (long)size, 0L);
}

bool isolate_landlock_restrict(const char *scratch)
{
    long abi = landlock_abi();
    long ruleset = abi < 0 ? -1 : make_ruleset(abi);
    if (ruleset < 0) {
        return false;
    }
    bool restricted = allow_beneath(ruleset, scratch, landlock_writes, O_RDONLY | O_DIRECTORY) &&
                      allow_beneath(ruleset, "/dev/null", landlock_write_file | landlock_truncate, O_RDONLY) &&
                      prctl(PR_SET_NO_NEW_PRIVS, 1L, 0L, 0L, 0L) == 0 && isolate_call(__NR_landlock_restrict_self, ruleset, 0L, 0L) == 0;
    int saved = errno;
    close((int)ruleset);
    errno = saved;
    return restricted;
}
