#include <errno.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <net/if.h>
#include <sched.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "buck2-auto-isolate.h"

#if defined(__x86_64__)
static const unsigned int native_architecture = AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
static const unsigned int native_architecture = AUDIT_ARCH_AARCH64;
#else
#error "buck2-auto-isolate knows x86_64 and aarch64 only"
#endif

enum { path_capacity = 4096, operation_name_length = 36, filter_capacity = 64, foreign_calls = 0x40000000 };
enum { lsm_get_self_attr_call = 459, lsm_set_self_attr_call = 460, lsm_list_modules_call = 461 };
#ifdef SYS_lsm_list_modules
_Static_assert(SYS_lsm_get_self_attr == lsm_get_self_attr_call && SYS_lsm_set_self_attr == lsm_set_self_attr_call
                   && SYS_lsm_list_modules == lsm_list_modules_call,
               "the numbers of the lsm calls are the kernel's");
#endif

static const unsigned int namespace_flags =
    CLONE_NEWNS | CLONE_NEWCGROUP | CLONE_NEWUTS | CLONE_NEWIPC | CLONE_NEWUSER | CLONE_NEWPID | CLONE_NEWNET;

static const unsigned int refused_calls[] = {
    SYS_bpf, SYS_fanotify_init, SYS_fsconfig, SYS_fsmount, SYS_fsopen, SYS_fspick, SYS_lookup_dcookie, lsm_get_self_attr_call,
    lsm_list_modules_call, lsm_set_self_attr_call, SYS_mount, SYS_mount_setattr, SYS_move_mount, SYS_open_tree, SYS_quotactl,
    SYS_quotactl_fd, SYS_setdomainname, SYS_sethostname, SYS_setns, SYS_syslog, SYS_umount2, SYS_unshare,
};

struct program {
    struct sock_filter code[filter_capacity];
    unsigned short length;
    unsigned short refusal;
};

static int bring_loopback_up(void)
{
    struct ifreq request;
    int control = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    memset(&request, 0, sizeof request);
    memcpy(request.ifr_name, "lo", sizeof "lo");
    int done = control >= 0 && ioctl(control, SIOCGIFFLAGS, &request) == 0;
    request.ifr_flags |= IFF_UP;
    done = done && ioctl(control, SIOCSIFFLAGS, &request) == 0;
    if (control >= 0) {
        close(control);
    }
    return done ? 0 : -1;
}

static int own_directory(const char *path, uid_t uid)
{
    struct stat status;
    if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
    }
    if (lstat(path, &status) != 0 || !S_ISDIR(status.st_mode)) {
        return -1;
    }
    return chown(path, uid, uid);
}

static int give_temporary_directory(const char *work_root, uid_t uid)
{
    char directory[path_capacity];
    char temporary[path_capacity];
    int operation_length = (int)(strlen(work_root) + 1 + operation_name_length);
    if (getcwd(directory, sizeof directory) == NULL || (int)strlen(directory) < operation_length) {
        return -1;
    }
    int written = snprintf(temporary, sizeof temporary, "%.*s/tmp", operation_length, directory);
    if (written < 0 || written >= (int)sizeof temporary || own_directory(temporary, uid) != 0) {
        return -1;
    }
    return setenv("TMPDIR", temporary, 1);
}

int isolate_action(const char *work_root, uid_t uid)
{
    if (give_temporary_directory(work_root, uid) != 0 || unshare(CLONE_NEWNET | CLONE_NEWIPC) != 0) {
        return -1;
    }
    return bring_loopback_up();
}

static void place(struct program *program, struct sock_filter instruction)
{
    program->code[program->length++] = instruction;
}

static unsigned char toward(const struct program *program, unsigned short target)
{
    return (unsigned char)(target - program->length - 1);
}

static void place_head(struct program *program)
{
    place(program, (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)));
    place(program, (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, native_architecture, 1, 0));
    place(program, (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM));
    place(program, (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)));
    place(program, (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, foreign_calls, toward(program, program->refusal), 0));
    for (size_t index = 0; index < sizeof refused_calls / sizeof refused_calls[0]; index++) {
        place(program, (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, refused_calls[index], toward(program, program->refusal), 0));
    }
}

static void place_tail(struct program *program)
{
    unsigned short missing = (unsigned short)(program->refusal + 1);
    place(program, (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_clone3, toward(program, missing), 0));
    place(program, (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_clone, 1, 0));
    place(program, (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
    place(program, (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])));
    place(program, (struct sock_filter)BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, namespace_flags, toward(program, program->refusal), 0));
    place(program, (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
    place(program, (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM));
    place(program, (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS));
}

int confine_action(void)
{
    static struct program program;
    program.length = 0;
    program.refusal = (unsigned short)(sizeof refused_calls / sizeof refused_calls[0] + 11);
    place_head(&program);
    place_tail(&program);
    if (program.length != program.refusal + 2) {
        return -1;
    }
    struct sock_fprog filter = {program.length, program.code};
    return prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &filter, 0, 0);
}
