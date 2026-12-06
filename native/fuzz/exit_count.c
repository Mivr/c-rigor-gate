#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include <errno.h>
#include <linux/seccomp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

long syscall(long number, ...);

enum { number_offset = 0, line_bytes = 4096, path_bytes = 64, notice_bytes = 256 };

static struct sock_filter exit_rules[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, number_offset),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_exit_group, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_USER_NOTIF),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};

static const struct sock_fprog exit_program = {.len = sizeof exit_rules / sizeof exit_rules[0], .filter = exit_rules};

static char map_line[line_bytes];

static _Alignas(16) unsigned char notice_space[notice_bytes];

const struct sock_fprog *fuzz_exit_filter(void)
{
    return &exit_program;
}

static bool line_names(const char *line, const char *path, unsigned long *start)
{
    unsigned long offset = 1;
    int consumed = 0;
    if (sscanf(line, "%lx-%*x %*4s %lx %*s %*s%n", start, &offset, &consumed) != 2 || offset != 0) {
        return false;
    }
    const char *name = line + consumed;
    while (*name == ' ') {
        name++;
    }
    size_t length = strlen(path);
    return strncmp(name, path, length) == 0 && name[length] == '\n';
}

static bool image_base(pid_t child, const char *path, unsigned long *base)
{
    char maps[path_bytes];
    snprintf(maps, sizeof maps, "/proc/%d/maps", (int)child);
    FILE *stream = fopen(maps, "re");
    bool found = false;
    while (stream != NULL && !found && fgets(map_line, sizeof map_line, stream) != NULL) {
        found = line_names(map_line, path, base);
    }
    if (stream != NULL) {
        fclose(stream);
    }
    return found;
}

static bool read_word(pid_t child, unsigned long address, unsigned long *word)
{
    struct iovec local = {word, sizeof *word};
    struct iovec remote = {(void *)(uintptr_t)address, sizeof *word};
    return syscall(__NR_process_vm_readv, (long)child, &local, 1L, &remote, 1L, 0L) == (long)sizeof *word;
}

static void read_count(const struct fuzz_exit_watch *watch, pid_t child)
{
    unsigned long base = 0;
    unsigned long object = 0;
    struct fuzz_count count = {true, 0, 0};
    const struct fuzz_layout *layout = watch->layout;
    bool known = image_base(child, watch->binary, &base) && read_word(child, base + layout->symbol, &object) && object != 0;
    known = known && read_word(child, object + layout->counter, &count.runs) && read_word(child, object + layout->option, &count.option);
    if (known) {
        *watch->count = count;
    }
}

static bool in_process(pid_t child, unsigned thread)
{
    char task[path_bytes];
    snprintf(task, sizeof task, "/proc/%d/task/%u", (int)child, thread);
    return access(task, F_OK) == 0;
}

bool fuzz_exit_ready(void *context, pid_t child)
{
    const struct fuzz_exit_watch *watch = context;
    struct seccomp_notif *notice = (struct seccomp_notif *)(void *)notice_space;
    memset(notice_space, 0, sizeof notice_space);
    if (ioctl(watch->listener, SECCOMP_IOCTL_NOTIF_RECV, notice) != 0) {
        return errno == ENOENT || errno == EINTR;
    }
    if (!watch->count->read && in_process(child, notice->pid)) {
        read_count(watch, child);
    }
    struct seccomp_notif_resp answer = {0, 0, 0, SECCOMP_USER_NOTIF_FLAG_CONTINUE};
    memcpy(&answer, notice, sizeof(uint64_t));
    ioctl(watch->listener, SECCOMP_IOCTL_NOTIF_SEND, &answer);
    return true;
}

bool fuzz_exit_sizes_fit(void)
{
    struct seccomp_notif_sizes sizes;
    if (syscall(__NR_seccomp, (long)SECCOMP_GET_NOTIF_SIZES, 0L, &sizes) != 0) {
        return false;
    }
    return sizes.seccomp_notif <= notice_bytes && sizes.seccomp_notif_resp <= sizeof(struct seccomp_notif_resp);
}
