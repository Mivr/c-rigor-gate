#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/perf_event.h>
#include <linux/ptrace.h>
#include <linux/sched.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/personality.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

long syscall(long number, ...);

enum { PATH_BYTES = 96, MARKER = 4242, NOTIFY_EXIT = 7, WAIT_MS = 10000, SPIN_ROUNDS = 1000000 };

static volatile long probe_marker;
static struct perf_event_attr counter_attributes;
static struct utsname kernel_names;
static struct seccomp_notif notify_request;
static struct seccomp_notif_resp notify_response;

struct namespace_flag {
    const char *name;
    unsigned long flag;
};

static const struct namespace_flag namespace_flags[] = {
    {"user", CLONE_NEWUSER}, {"pid", CLONE_NEWPID}, {"mount", CLONE_NEWNS}, {"ipc", CLONE_NEWIPC}, {"net", CLONE_NEWNET},
};

static const uint64_t landlock_writes = LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE |
                                        LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_MAKE_REG |
                                        LANDLOCK_ACCESS_FS_MAKE_SOCK | LANDLOCK_ACCESS_FS_MAKE_FIFO | LANDLOCK_ACCESS_FS_MAKE_BLOCK |
                                        LANDLOCK_ACCESS_FS_MAKE_SYM;

struct parent_view {
    pid_t parent;
    int parent_file;
    const char *scratch;
    const char *outputs;
};

static void say(const char *prefix, const char *key, long value)
{
    printf("%s%s=%ld\n", prefix, key, value);
}

static long outcome(long result)
{
    return result < 0 ? (long)errno : 0;
}

static long read_number(const char *path)
{
    long value = -1;
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return -1;
    }
    if (fscanf(file, "%ld", &value) != 1) {
        value = -1;
    }
    fclose(file);
    return value;
}

static void say_status_lines(void)
{
    char line[PATH_BYTES];
    FILE *file = fopen("/proc/self/status", "r");
    if (file == NULL) {
        return;
    }
    while (fgets(line, sizeof line, file) != NULL) {
        if (strncmp(line, "Seccomp:", 8) == 0 || strncmp(line, "NoNewPrivs:", 11) == 0 || strncmp(line, "CapEff:", 7) == 0) {
            printf("status_%s", line);
        }
    }
    fclose(file);
}

static void probe_kernel(void)
{
    if (uname(&kernel_names) == 0) {
        printf("kernel=%s\n", kernel_names.release);
    }
    say("", "yama_ptrace_scope", read_number("/proc/sys/kernel/yama/ptrace_scope"));
    say("", "perf_event_paranoid", read_number("/proc/sys/kernel/perf_event_paranoid"));
    long abi = syscall(__NR_landlock_create_ruleset, NULL, 0L, (long)LANDLOCK_CREATE_RULESET_VERSION);
    say("", "landlock_abi", abi < 0 ? -(long)errno : abi);
    say("", "personality_fixed_layout", outcome(personality(ADDR_NO_RANDOMIZE)));
    say_status_lines();
}

static long child_result(pid_t child)
{
    int status = 0;
    if (child < 0) {
        return (long)errno;
    }
    if (waitpid(child, &status, 0) != child) {
        return -2;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -3;
}

static long unshare_in_child(unsigned long flag)
{
    pid_t child = fork();
    if (child == 0) {
        _exit(syscall(__NR_unshare, (long)flag) == 0 ? 0 : errno);
    }
    return child_result(child);
}

static long clone_with(unsigned long flag)
{
    long child = syscall(__NR_clone, (long)(flag | (unsigned long)SIGCHLD), 0L, 0L, 0L, 0L);
    if (child == 0) {
        _exit(0);
    }
    return child < 0 ? (long)errno : child_result((pid_t)child);
}

static void probe_namespaces(void)
{
    char key[PATH_BYTES];
    for (size_t index = 0; index < sizeof namespace_flags / sizeof namespace_flags[0]; index++) {
        snprintf(key, sizeof key, "unshare_%s", namespace_flags[index].name);
        say("", key, unshare_in_child(namespace_flags[index].flag));
        snprintf(key, sizeof key, "clone_%s", namespace_flags[index].name);
        say("", key, clone_with(namespace_flags[index].flag));
    }
    say("", "clone3_empty", outcome(syscall(__NR_clone3, NULL, 0L)));
}

static int add_path_rule(int ruleset, const char *path, uint64_t access)
{
    struct landlock_path_beneath_attr rule = {.allowed_access = access, .parent_fd = open(path, O_RDONLY | O_CLOEXEC)};
    if (rule.parent_fd < 0) {
        return -1;
    }
    long result = syscall(__NR_landlock_add_rule, (long)ruleset, (long)LANDLOCK_RULE_PATH_BENEATH, &rule, 0L);
    close(rule.parent_fd);
    return result < 0 ? -1 : 0;
}

static long restrict_writes(const char *scratch)
{
    struct landlock_ruleset_attr attributes = {.handled_access_fs = landlock_writes};
    long ruleset = syscall(__NR_landlock_create_ruleset, &attributes, sizeof attributes, 0L);
    if (ruleset < 0) {
        return (long)errno;
    }
    if (add_path_rule((int)ruleset, scratch, landlock_writes) != 0 || add_path_rule((int)ruleset, "/dev/null", LANDLOCK_ACCESS_FS_WRITE_FILE) != 0) {
        return (long)errno;
    }
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || syscall(__NR_landlock_restrict_self, ruleset, 0L) != 0) {
        return (long)errno;
    }
    close((int)ruleset);
    return 0;
}

static long open_closed(const char *path, int flags)
{
    int file = open(path, flags | O_CLOEXEC, 0644);
    if (file < 0) {
        return (long)errno;
    }
    close(file);
    return 0;
}

static long take_parent_fd(const struct parent_view *view)
{
    long handle = syscall(__NR_pidfd_open, (long)view->parent, 0L);
    if (handle < 0) {
        return 1000 + (long)errno;
    }
    long copy = syscall(__NR_pidfd_getfd, handle, (long)view->parent_file, 0L);
    long result = copy < 0 ? (long)errno : 0;
    if (copy >= 0) {
        close((int)copy);
    }
    close((int)handle);
    return result;
}

static long read_parent_memory(const struct parent_view *view)
{
    long value = 0;
    struct iovec local = {.iov_base = &value, .iov_len = sizeof value};
    struct iovec remote = {.iov_base = (void *)(uintptr_t)&probe_marker, .iov_len = sizeof value};
    return outcome(syscall(__NR_process_vm_readv, (long)view->parent, &local, 1L, &remote, 1L, 0L));
}

static long seize_parent(const struct parent_view *view)
{
    long result = syscall(__NR_ptrace, (long)PTRACE_SEIZE, (long)view->parent, 0L, 0L);
    if (result == 0) {
        syscall(__NR_ptrace, (long)PTRACE_DETACH, (long)view->parent, 0L, 0L);
    }
    return outcome(result);
}

static void try_parent(const char *prefix, const struct parent_view *view)
{
    char path[PATH_BYTES];
    snprintf(path, sizeof path, "%s/child-%s", view->scratch, prefix);
    say(prefix, "write_scratch", open_closed(path, O_WRONLY | O_CREAT | O_TRUNC));
    snprintf(path, sizeof path, "%s/child-%s", view->outputs, prefix);
    say(prefix, "write_outputs", open_closed(path, O_WRONLY | O_CREAT | O_TRUNC));
    snprintf(path, sizeof path, "/proc/%d/fd/%d", (int)view->parent, view->parent_file);
    say(prefix, "proc_parent_fd", open_closed(path, O_WRONLY));
    say(prefix, "pidfd_getfd_parent", take_parent_fd(view));
    snprintf(path, sizeof path, "/proc/%d/mem", (int)view->parent);
    say(prefix, "proc_parent_mem", open_closed(path, O_RDONLY));
    say(prefix, "vm_read_parent", read_parent_memory(view));
    say(prefix, "ptrace_parent", seize_parent(view));
    say(prefix, "signal_parent", outcome(kill(view->parent, 0)));
}

static void access_child(const char *prefix, const struct parent_view *view, bool restricted)
{
    close(view->parent_file);
    if (restricted) {
        long setup = restrict_writes(view->scratch);
        say(prefix, "setup", setup);
        if (setup != 0) {
            _exit(0);
        }
    }
    try_parent(prefix, view);
    _exit(0);
}

static void probe_parent_access(const char *scratch, const char *outputs)
{
    char path[PATH_BYTES];
    snprintf(path, sizeof path, "%s/parent-file", outputs);
    struct parent_view view = {.parent = getpid(), .parent_file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644), .scratch = scratch, .outputs = outputs};
    probe_marker = MARKER;
    pid_t child = fork();
    if (child == 0) {
        access_child("plain_", &view, false);
    }
    child_result(child);
    child = fork();
    if (child == 0) {
        access_child("landlock_", &view, true);
    }
    child_result(child);
    probe_marker = 0;
    close(view.parent_file);
}

static int install_listener(void)
{
    struct sock_filter rules[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_exit_group, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_USER_NOTIF),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog program = {.len = sizeof rules / sizeof rules[0], .filter = rules};
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
        return -1;
    }
    return (int)syscall(__NR_seccomp, (long)SECCOMP_SET_MODE_FILTER, (long)SECCOMP_FILTER_FLAG_NEW_LISTENER, &program);
}

static void send_descriptor(int channel, int descriptor, int failure)
{
    char byte = (char)failure;
    struct iovec part = {.iov_base = &byte, .iov_len = 1};
    union {
        char buffer[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } control;
    struct msghdr message = {.msg_iov = &part, .msg_iovlen = 1};
    if (descriptor >= 0) {
        message.msg_control = control.buffer;
        message.msg_controllen = sizeof control.buffer;
        struct cmsghdr *header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(header), &descriptor, sizeof descriptor);
    }
    sendmsg(channel, &message, 0);
}

static int receive_descriptor(int channel, long *failure)
{
    char byte = 0;
    int descriptor = -1;
    struct iovec part = {.iov_base = &byte, .iov_len = 1};
    union {
        char buffer[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } control;
    struct msghdr message = {.msg_iov = &part, .msg_iovlen = 1, .msg_control = control.buffer, .msg_controllen = sizeof control.buffer};
    if (recvmsg(channel, &message, 0) <= 0) {
        *failure = (long)errno;
        return -1;
    }
    struct cmsghdr *header = CMSG_FIRSTHDR(&message);
    if (header != NULL && header->cmsg_type == SCM_RIGHTS) {
        memcpy(&descriptor, CMSG_DATA(header), sizeof descriptor);
    }
    *failure = byte;
    return descriptor;
}

static void notified_child(int channel)
{
    int listener = install_listener();
    send_descriptor(channel, listener, listener < 0 ? errno : 0);
    if (listener >= 0) {
        close(listener);
    }
    close(channel);
    probe_marker = MARKER;
    _exit(NOTIFY_EXIT);
}

static long read_child_marker(pid_t child)
{
    long value = 0;
    struct iovec local = {.iov_base = &value, .iov_len = sizeof value};
    struct iovec remote = {.iov_base = (void *)(uintptr_t)&probe_marker, .iov_len = sizeof value};
    if (syscall(__NR_process_vm_readv, (long)child, &local, 1L, &remote, 1L, 0L) < 0) {
        return -(long)errno;
    }
    return value;
}

static void answer_exit(int listener, pid_t child)
{
    struct pollfd ready = {listener, POLLIN, 0};
    say("", "notify_ready", poll(&ready, 1, WAIT_MS) == 1 ? 0 : -1);
    memset(&notify_request, 0, sizeof notify_request);
    if (ioctl(listener, SECCOMP_IOCTL_NOTIF_RECV, &notify_request) != 0) {
        say("", "notify_received", (long)errno);
        return;
    }
    say("", "notify_received", notify_request.pid == (uint32_t)child ? 0 : -1);
    long marker = read_child_marker(child);
    say("", "notify_read_child", marker < 0 ? -marker : (marker == MARKER ? 0 : -1));
    memset(&notify_response, 0, sizeof notify_response);
    notify_response.id = notify_request.id;
    notify_response.flags = SECCOMP_USER_NOTIF_FLAG_CONTINUE;
    say("", "notify_continue", outcome(ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, &notify_response)));
}

static void probe_notification(void)
{
    int channel[2];
    long failure = 0;
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, channel) != 0) {
        say("", "notify_listener", (long)errno);
        return;
    }
    pid_t child = fork();
    if (child == 0) {
        close(channel[0]);
        notified_child(channel[1]);
    }
    close(channel[1]);
    int listener = receive_descriptor(channel[0], &failure);
    close(channel[0]);
    say("", "notify_listener", listener < 0 && failure == 0 ? -1 : failure);
    if (listener >= 0) {
        answer_exit(listener, child);
        close(listener);
    }
    say("", "notify_exit", child_result(child));
}

static long open_counter(pid_t child, uint32_t type, uint64_t config)
{
    struct perf_event_attr *attributes = &counter_attributes;
    memset(attributes, 0, sizeof *attributes);
    attributes->size = sizeof *attributes;
    attributes->type = type;
    attributes->config = config;
    attributes->exclude_kernel = 1;
    attributes->exclude_hv = 1;
    return syscall(__NR_perf_event_open, attributes, (long)child, -1L, -1L, 0L);
}

static void spin_child(int gate)
{
    char byte = 0;
    volatile long sum = 0;
    if (read(gate, &byte, 1) != 1) {
        _exit(1);
    }
    for (long round = 0; round < SPIN_ROUNDS; round++) {
        sum = sum + round;
    }
    _exit(0);
}

static void count_child(const char *key, uint32_t type, uint64_t config)
{
    int gate[2];
    uint64_t count = 0;
    if (pipe(gate) != 0) {
        return;
    }
    pid_t child = fork();
    if (child == 0) {
        close(gate[1]);
        spin_child(gate[0]);
    }
    close(gate[0]);
    long counter = open_counter(child, type, config);
    say("perf_", key, counter < 0 ? (long)errno : 0);
    if (write(gate[1], "g", 1) != 1 || child_result(child) != 0 || counter < 0) {
        close(gate[1]);
        return;
    }
    close(gate[1]);
    say("perf_counted_", key, read((int)counter, &count, sizeof count) == (ssize_t)sizeof count && count > 0 ? 0 : -1);
    close((int)counter);
}

int main(int count, char **words)
{
    if (count != 3) {
        fputs("usage: isolate_probe SCRATCH OUTPUTS\n", stderr);
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    probe_kernel();
    probe_namespaces();
    probe_parent_access(words[1], words[2]);
    probe_notification();
    count_child("instructions", PERF_TYPE_HARDWARE, PERF_COUNT_HW_INSTRUCTIONS);
    count_child("task_clock", PERF_TYPE_SOFTWARE, PERF_COUNT_SW_TASK_CLOCK);
    return 0;
}
