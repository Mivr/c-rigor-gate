#define _POSIX_C_SOURCE 200809L

#include "isolate_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/utsname.h>

enum rule_kind {
    deny_always,
    deny_listed,
    allow_listed_next,
    deny_type_next,
    allow_listed,
    deny_masked,
    unknown_call,
    allow_self,
    allow_self_or_group,
    allow_zero_or_self,
    allow_own_form,
    allow_secret
};

enum {
    listed_capacity = 3,
    filter_capacity = 400,
    secret_halves = 6,
    foreign_numbers = 0x40000000,
    number_offset = 0,
    namespace_flags = 0x7e020000,
    set_owner_extended = 15,
    socket_set_owner = 0x8901,
    socket_set_group = 0x8902,
    set_lease = 1024,
    socket_type_bits = 0xf,
    sequenced_packets = 5,
    tcp_protocol = 6,
    udp_protocol = 17,
    who_process = 0,
    io_who_process = 1,
    trace_me = 0,
    number_fchmodat2 = 452,
    number_setxattrat = 463,
    number_removexattrat = 466,
};

struct rule {
    long number;
    enum rule_kind kind;
    unsigned argument;
    unsigned count;
    uint32_t listed[listed_capacity];
};

static const struct rule core_rules[] = {
    {__NR_kill, allow_self_or_group, 0, 0, {0}},
    {__NR_tkill, allow_self, 0, 0, {0}},
    {__NR_tgkill, allow_self, 0, 0, {0}},
    {__NR_rt_sigqueueinfo, allow_self, 0, 0, {0}},
    {__NR_rt_tgsigqueueinfo, allow_self, 0, 0, {0}},
    {__NR_pidfd_send_signal, deny_always, 0, 0, {0}},
    {__NR_fcntl, deny_listed, 1, 3, {F_SETOWN, set_owner_extended, set_lease}},
    {__NR_ioctl, deny_listed, 1, 2, {socket_set_owner, socket_set_group}},
    {__NR_socket, allow_listed_next, 0, 2, {AF_INET, AF_INET6}},
    {__NR_socket, deny_type_next, 1, 1, {sequenced_packets}},
    {__NR_socket, allow_listed, 2, 3, {0, tcp_protocol, udp_protocol}},
    {__NR_socketpair, allow_listed, 0, 1, {AF_UNIX}},
    {__NR_shmget, deny_always, 0, 0, {0}},
    {__NR_shmat, deny_always, 0, 0, {0}},
    {__NR_shmctl, deny_always, 0, 0, {0}},
    {__NR_msgget, deny_always, 0, 0, {0}},
    {__NR_msgsnd, deny_always, 0, 0, {0}},
    {__NR_msgrcv, deny_always, 0, 0, {0}},
    {__NR_msgctl, deny_always, 0, 0, {0}},
    {__NR_semget, deny_always, 0, 0, {0}},
    {__NR_semop, deny_always, 0, 0, {0}},
    {__NR_semtimedop, deny_always, 0, 0, {0}},
    {__NR_semctl, deny_always, 0, 0, {0}},
    {__NR_io_uring_setup, deny_always, 0, 0, {0}},
    {__NR_io_uring_enter, deny_always, 0, 0, {0}},
    {__NR_io_uring_register, deny_always, 0, 0, {0}},
    {__NR_unshare, deny_always, 0, 0, {0}},
    {__NR_setns, deny_always, 0, 0, {0}},
    {__NR_clone, deny_masked, 0, 1, {namespace_flags}},
    {__NR_clone3, unknown_call, 0, 0, {0}},
    {__NR_execveat, deny_always, 0, 0, {0}},
    {__NR_prlimit64, allow_zero_or_self, 0, 0, {0}},
    {__NR_sched_setaffinity, allow_zero_or_self, 0, 0, {0}},
    {__NR_sched_setscheduler, allow_zero_or_self, 0, 0, {0}},
    {__NR_sched_setparam, allow_zero_or_self, 0, 0, {0}},
    {__NR_sched_setattr, allow_zero_or_self, 0, 0, {0}},
    {__NR_setpriority, allow_own_form, 1, 1, {who_process}},
    {__NR_ioprio_set, allow_own_form, 1, 1, {io_who_process}},
    {__NR_ptrace, deny_listed, 0, 1, {trace_me}},
    {__NR_chmod, deny_always, 0, 0, {0}},
    {__NR_fchmod, deny_always, 0, 0, {0}},
    {__NR_fchmodat, deny_always, 0, 0, {0}},
    {number_fchmodat2, deny_always, 0, 0, {0}},
    {__NR_chown, deny_always, 0, 0, {0}},
    {__NR_fchown, deny_always, 0, 0, {0}},
    {__NR_lchown, deny_always, 0, 0, {0}},
    {__NR_fchownat, deny_always, 0, 0, {0}},
    {__NR_utime, deny_always, 0, 0, {0}},
    {__NR_utimes, deny_always, 0, 0, {0}},
    {__NR_futimesat, deny_always, 0, 0, {0}},
    {__NR_utimensat, deny_always, 0, 0, {0}},
    {__NR_setxattr, deny_always, 0, 0, {0}},
    {__NR_lsetxattr, deny_always, 0, 0, {0}},
    {__NR_fsetxattr, deny_always, 0, 0, {0}},
    {__NR_removexattr, deny_always, 0, 0, {0}},
    {__NR_lremovexattr, deny_always, 0, 0, {0}},
    {__NR_fremovexattr, deny_always, 0, 0, {0}},
    {number_setxattrat, deny_always, 0, 0, {0}},
    {number_removexattrat, deny_always, 0, 0, {0}},
    {__NR_add_key, deny_always, 0, 0, {0}},
    {__NR_request_key, deny_always, 0, 0, {0}},
    {__NR_keyctl, deny_always, 0, 0, {0}},
    {__NR_mq_open, deny_always, 0, 0, {0}},
    {__NR_mq_unlink, deny_always, 0, 0, {0}},
    {__NR_execve, allow_secret, 0, 0, {0}},
};

static struct sock_filter steps[filter_capacity];
static unsigned step_count;

static void emit(unsigned short code, uint32_t value, unsigned when_true, unsigned when_false)
{
    if (step_count < filter_capacity) {
        steps[step_count] = (struct sock_filter){code, (uint8_t)when_true, (uint8_t)when_false, value};
    }
    step_count++;
}

static void load(uint32_t offset)
{
    emit(BPF_LD | BPF_W | BPF_ABS, offset, 0, 0);
}

static void give(uint32_t action)
{
    emit(BPF_RET | BPF_K, action, 0, 0);
}

static uint32_t argument_offset(unsigned argument, unsigned half)
{
    return (uint32_t)(offsetof(struct seccomp_data, args) + argument * sizeof(uint64_t) + half * sizeof(uint32_t));
}

static unsigned body_length(const struct rule *rule)
{
    switch (rule->kind) {
    case deny_always:
    case unknown_call:
        return 1;
    case deny_masked:
    case deny_type_next:
        return 4;
    case allow_listed_next:
        return rule->count + 2;
    case allow_own_form:
        return 7;
    case allow_secret:
        return secret_halves * 2 + 2;
    default:
        return rule->count + 3;
    }
}

static void emit_listed(const struct rule *rule, uint32_t when_listed, uint32_t otherwise)
{
    load(argument_offset(rule->argument, 0));
    for (unsigned i = 0; i < rule->count; i++) {
        emit(BPF_JMP | BPF_JEQ | BPF_K, rule->listed[i], rule->count - i, 0);
    }
    give(otherwise);
    give(when_listed);
}

static void emit_listed_next(const struct rule *rule)
{
    load(argument_offset(rule->argument, 0));
    for (unsigned i = 0; i < rule->count; i++) {
        emit(BPF_JMP | BPF_JEQ | BPF_K, rule->listed[i], rule->count - i, 0);
    }
    give(SECCOMP_RET_ERRNO | EPERM);
}

static void emit_type_next(const struct rule *rule)
{
    load(argument_offset(rule->argument, 0));
    emit(BPF_ALU | BPF_AND | BPF_K, socket_type_bits, 0, 0);
    emit(BPF_JMP | BPF_JEQ | BPF_K, rule->listed[0], 0, 1);
    give(SECCOMP_RET_ERRNO | EPERM);
}

static void emit_own_form(const struct rule *rule)
{
    load(argument_offset(0, 0));
    emit(BPF_JMP | BPF_JEQ | BPF_K, rule->listed[0], 0, 3);
    load(argument_offset(rule->argument, 0));
    emit(BPF_JMP | BPF_JEQ | BPF_K, 0, 2, 0);
    emit(BPF_JMP | BPF_JEQ | BPF_K, rule->listed[1], 1, 0);
    give(SECCOMP_RET_ERRNO | EPERM);
    give(SECCOMP_RET_ALLOW);
}

static void emit_secret(const uint64_t *secret)
{
    for (unsigned i = 0; i < secret_halves; i++) {
        load(argument_offset(isolate_secret_words + i / 2, i % 2));
        emit(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)(secret[i / 2] >> (32 * (i % 2))), 0, (secret_halves - 1 - i) * 2 + 1);
    }
    give(SECCOMP_RET_ALLOW);
    give(SECCOMP_RET_ERRNO | EPERM);
}

static void emit_masked(const struct rule *rule)
{
    load(argument_offset(rule->argument, 0));
    emit(BPF_JMP | BPF_JSET | BPF_K, rule->listed[0], 0, 1);
    give(SECCOMP_RET_ERRNO | EPERM);
    give(SECCOMP_RET_ALLOW);
}

static struct rule with_self(const struct rule *rule, pid_t self)
{
    struct rule own = *rule;
    uint32_t pid = (uint32_t)self;
    if (rule->kind == allow_own_form) {
        own.listed[1] = pid;
        return own;
    }
    own.listed[0] = pid;
    own.listed[1] = 0;
    own.listed[2] = (uint32_t)-self;
    own.count = rule->kind == allow_self ? 1 : rule->kind == allow_zero_or_self ? 2 : 3;
    return own;
}

static bool names_self(enum rule_kind kind)
{
    return kind == allow_self || kind == allow_self_or_group || kind == allow_zero_or_self || kind == allow_own_form;
}

static bool emit_shaped(const struct rule *own)
{
    switch (own->kind) {
    case deny_masked:
        emit_masked(own);
        return true;
    case deny_type_next:
        emit_type_next(own);
        return true;
    case allow_listed_next:
        emit_listed_next(own);
        return true;
    case allow_own_form:
        emit_own_form(own);
        return true;
    default:
        return false;
    }
}

static void emit_body(const struct rule *own, const uint64_t *secret)
{
    if (own->kind == deny_always || own->kind == unknown_call) {
        give(SECCOMP_RET_ERRNO | (own->kind == deny_always ? EPERM : ENOSYS));
    } else if (own->kind == allow_secret) {
        emit_secret(secret);
    } else if (own->kind == deny_listed) {
        emit_listed(own, SECCOMP_RET_ERRNO | EPERM, SECCOMP_RET_ALLOW);
    } else if (!emit_shaped(own)) {
        emit_listed(own, SECCOMP_RET_ALLOW, SECCOMP_RET_ERRNO | EPERM);
    }
}

static void emit_rule(const struct rule *rule, pid_t self, const uint64_t *secret)
{
    struct rule own = names_self(rule->kind) ? with_self(rule, self) : *rule;
    load(number_offset);
    emit(BPF_JMP | BPF_JEQ | BPF_K, (uint32_t)own.number, 0, body_length(&own));
    emit_body(&own, secret);
}

static uint32_t native_architecture(void)
{
    struct utsname names;
    if (uname(&names) != 0) {
        return 0;
    }
    if (strcmp(names.machine, "x86_64") == 0) {
        return AUDIT_ARCH_X86_64;
    }
    return strcmp(names.machine, "aarch64") == 0 ? AUDIT_ARCH_AARCH64 : 0;
}

static void emit_head(uint32_t architecture)
{
    load(offsetof(struct seccomp_data, arch));
    emit(BPF_JMP | BPF_JEQ | BPF_K, architecture, 1, 0);
    give(SECCOMP_RET_KILL_PROCESS);
    load(number_offset);
    emit(BPF_JMP | BPF_JGE | BPF_K, foreign_numbers, 0, 1);
    give(SECCOMP_RET_KILL_PROCESS);
}

bool isolate_filter_install(pid_t self, const uint64_t *secret)
{
    uint32_t architecture = native_architecture();
    step_count = 0;
    emit_head(architecture);
    for (size_t i = 0; i < sizeof core_rules / sizeof core_rules[0]; i++) {
        emit_rule(&core_rules[i], self, secret);
    }
    give(SECCOMP_RET_ALLOW);
    if (architecture == 0 || step_count > filter_capacity) {
        errno = EOPNOTSUPP;
        return false;
    }
    struct sock_fprog program = {.len = (unsigned short)step_count, .filter = steps};
    return isolate_call(__NR_seccomp, SECCOMP_SET_MODE_FILTER, 0L, (long)&program) == 0;
}
