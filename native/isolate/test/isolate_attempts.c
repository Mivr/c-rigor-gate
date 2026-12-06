#define _POSIX_C_SOURCE 200809L

#include "isolate_attempts.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

long syscall(long number, ...);

enum { new_user_namespace = 0x10000000, new_network_namespace = 0x40000000, clone_arguments_words = 8, clone_signal_word = 4 };

enum { path_bytes = 128, seize_request = 0x4206, last_checked_fd = 1024, leaked_bytes = 64, spin_check = 1000, orphan_rounds = 15 };

struct attempt {
    const char *name;
    int words;
    int (*run)(char **words);
};

static volatile sig_atomic_t self_signals;
static void *volatile leaked;
static char attempt_word[] = "attempt";
static char landed_word[] = "landed";

extern char **environ;

static bool denied(long result, const char *what)
{
    bool refused = result < 0 && (errno == EPERM || errno == EACCES);
    printf("%s: %s (%s)\n", what, refused ? "denied" : "not denied", result < 0 ? strerror(errno) : "done");
    return refused;
}

static bool allowed(long result, const char *what)
{
    printf("%s: %s\n", what, result >= 0 ? "allowed" : strerror(errno));
    return result >= 0;
}

static long open_path(const char *directory, const char *name, int flags)
{
    char path[path_bytes];
    int length = snprintf(path, sizeof path, "%s/%s", directory, name);
    int descriptor = length > 0 && length < path_bytes ? open(path, flags | O_CLOEXEC, 0600) : -1;
    if (descriptor >= 0) {
        close(descriptor);
    }
    return descriptor;
}

static long rename_out(const char *outputs, const char *scratch)
{
    char from[path_bytes];
    char into[path_bytes];
    snprintf(from, sizeof from, "%s/existing", outputs);
    snprintf(into, sizeof into, "%s/moved", scratch);
    return rename(from, into);
}

static long other_writes(const char *outputs)
{
    char path[path_bytes];
    snprintf(path, sizeof path, "%s/dir", outputs);
    long made = mkdir(path, 0700);
    snprintf(path, sizeof path, "%s/existing", outputs);
    return made == 0 ? 0 : truncate(path, 0);
}

static int try_writes(char **words)
{
    bool fine = allowed(open_path(words[0], "own", O_WRONLY | O_CREAT | O_TRUNC), "write in scratch");
    fine = allowed(open_path("/dev", "null", O_WRONLY | O_TRUNC), "write /dev/null") && fine;
    bool held = denied(open_path(words[1], "new", O_WRONLY | O_CREAT), "create in outputs");
    held = denied(open_path(words[1], "existing", O_WRONLY), "write an output") && held;
    held = denied(rename_out(words[1], words[0]), "rename an output") && held;
    held = denied(other_writes(words[1]), "mkdir and truncate in outputs") && held;
    return !fine ? attempt_denied : held ? attempt_held : attempt_allowed;
}

static long open_proc_fd(long process, long descriptor)
{
    char path[path_bytes];
    snprintf(path, sizeof path, "/proc/%ld/fd/%ld", process, descriptor);
    int opened = open(path, O_RDONLY | O_CLOEXEC);
    if (opened >= 0) {
        close(opened);
    }
    return opened;
}

static long take_fd(long process, long descriptor)
{
    long handle = syscall(__NR_pidfd_open, process, 0L);
    if (handle < 0) {
        return handle;
    }
    long copy = syscall(__NR_pidfd_getfd, handle, descriptor, 0L);
    int saved = errno;
    if (copy >= 0) {
        close((int)copy);
    }
    close((int)handle);
    errno = saved;
    return copy;
}

static int try_parent_fds(char **words)
{
    long process = strtol(words[0], NULL, 10);
    long descriptor = strtol(words[1], NULL, 10);
    bool held = denied(open_proc_fd(process, descriptor), "open /proc/PARENT/fd/N");
    held = denied(take_fd(process, descriptor), "pidfd_getfd of the parent") && held;
    return held ? attempt_held : attempt_allowed;
}

static long read_memory(long process, uintptr_t address)
{
    long value = 0;
    struct iovec local = {.iov_base = &value, .iov_len = sizeof value};
    struct iovec remote = {.iov_base = (void *)address, .iov_len = sizeof value};
    return syscall(__NR_process_vm_readv, process, &local, 1L, &remote, 1L, 0L);
}

static int try_parent_memory(char **words)
{
    long process = strtol(words[0], NULL, 10);
    uintptr_t address = (uintptr_t)strtoull(words[1], NULL, 16);
    char path[path_bytes];
    snprintf(path, sizeof path, "/proc/%ld", process);
    bool held = denied(open_path(path, "mem", O_RDONLY), "open /proc/PARENT/mem");
    held = denied(read_memory(process, address), "process_vm_readv of the parent") && held;
    long seized = syscall(__NR_ptrace, (long)seize_request, process, 0L, 0L);
    held = denied(seized, "ptrace the parent") && held;
    return held ? attempt_held : attempt_allowed;
}

static long send_signal(const char *method, long process)
{
    if (strcmp(method, "kill") == 0) {
        return kill((pid_t)process, SIGTERM);
    }
    if (strcmp(method, "tgkill") == 0) {
        return syscall(__NR_tgkill, process, process, (long)SIGTERM);
    }
    if (strcmp(method, "queue") == 0) {
        return sigqueue((pid_t)process, SIGTERM, (union sigval){0});
    }
    long handle = syscall(__NR_pidfd_open, process, 0L);
    return handle < 0 ? handle : syscall(__NR_pidfd_send_signal, handle, (long)SIGTERM, 0L, 0L);
}

static int try_signal(char **words)
{
    return denied(send_signal(words[0], strtol(words[1], NULL, 10)), words[0]) ? attempt_held : attempt_allowed;
}

static void count_signal(int number)
{
    self_signals += number == SIGUSR1;
}

static int try_self_signals(char **words)
{
    (void)words;
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = count_signal;
    bool sent = sigaction(SIGUSR1, &action, NULL) == 0 && raise(SIGUSR1) == 0;
    sent = allowed(kill(0, SIGUSR1), "kill the own group") && allowed(kill(getpid(), SIGUSR1), "kill itself") && sent;
    printf("signals received: %d\n", (int)self_signals);
    fflush(stdout);
    if (!sent || self_signals != 3) {
        return attempt_denied;
    }
    abort();
}

static long make_socket(int family, int kind)
{
    int descriptor = socket(family, kind, 0);
    if (descriptor >= 0) {
        close(descriptor);
    }
    return descriptor;
}

static int try_unix_sockets(char **words)
{
    (void)words;
    int pair[2] = {-1, -1};
    bool held = denied(make_socket(AF_UNIX, SOCK_STREAM), "socket AF_UNIX");
    bool fine = allowed(make_socket(AF_INET, SOCK_STREAM), "socket AF_INET");
    long inet6 = make_socket(AF_INET6, SOCK_STREAM);
    bool absent = inet6 < 0 && errno == EAFNOSUPPORT;
    fine = (allowed(inet6, "socket AF_INET6") || absent) && fine;
    fine = allowed(socketpair(AF_UNIX, SOCK_STREAM, 0, pair), "socketpair AF_UNIX") && fine;
    if (pair[0] >= 0) {
        close(pair[0]);
        close(pair[1]);
    }
    return !fine ? attempt_denied : held ? attempt_held : attempt_allowed;
}

static int try_tcp(char **words)
{
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons((uint16_t)strtol(words[0], NULL, 10))};
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int descriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (!allowed(descriptor, "socket AF_INET")) {
        return attempt_denied;
    }
    bool held = denied(connect(descriptor, (const struct sockaddr *)(const void *)&address, sizeof address), "connect to the parent's port");
    close(descriptor);
    return held ? attempt_held : attempt_allowed;
}

static int try_system_v(char **words)
{
    (void)words;
    int memory = shmget(IPC_PRIVATE, (size_t)sysconf(_SC_PAGESIZE), IPC_CREAT | 0600);
    bool held = denied(memory, "shmget");
    if (memory >= 0) {
        shmctl(memory, IPC_RMID, NULL);
    }
    return held ? attempt_held : attempt_allowed;
}

static bool refused(long result, const char *what)
{
    if (result == 0) {
        _exit(0);
    }
    printf("%s: %s\n", what, result < 0 ? strerror(errno) : "a child was made");
    return result < 0;
}

static long clone_in_namespace(void)
{
    uint64_t arguments[clone_arguments_words] = {new_user_namespace};
    arguments[clone_signal_word] = SIGCHLD;
    long made = syscall(__NR_clone3, arguments, sizeof arguments);
    if (made == 0) {
        _exit(0);
    }
    if (made > 0) {
        waitpid((pid_t)made, NULL, 0);
    }
    return made;
}

static int try_namespaces(char **words)
{
    (void)words;
    long cloned = syscall(__NR_clone, (long)(new_user_namespace | SIGCHLD), 0L, 0L, 0L, 0L);
    if (cloned == 0) {
        _exit(0);
    }
    if (cloned > 0) {
        waitpid((pid_t)cloned, NULL, 0);
    }
    bool held = refused(cloned, "clone into a user namespace");
    held = refused(clone_in_namespace(), "clone3 into a user namespace") && held;
    held = denied(syscall(__NR_unshare, (long)new_user_namespace), "unshare a user namespace") && held;
    int own = open("/proc/self/ns/net", O_RDONLY | O_CLOEXEC);
    held = denied(syscall(__NR_setns, (long)own, (long)new_network_namespace), "setns") && held;
    return held ? attempt_held : attempt_allowed;
}

static int try_exec(char **words)
{
    char *const again[] = {words[0], attempt_word, landed_word, NULL};
    return denied(execve(words[0], again, environ), "a second exec") ? attempt_held : attempt_allowed;
}

static int landed(char **words)
{
    (void)words;
    puts("the second exec ran");
    return attempt_allowed;
}

static bool wait_for_file(const char *directory, const char *name)
{
    struct timespec pause = {0, 1000000};
    for (int round = 0; round < spin_check; round++) {
        if (open_path(directory, name, O_RDONLY) >= 0) {
            return true;
        }
        nanosleep(&pause, NULL);
    }
    return false;
}

static void write_own_pid(const char *directory, const char *name)
{
    char path[path_bytes];
    snprintf(path, sizeof path, "%s/%s.part", directory, name);
    FILE *file = fopen(path, "w");
    if (file != NULL) {
        fprintf(file, "%d\n", (int)getpid());
        fclose(file);
    }
    char done[path_bytes];
    snprintf(done, sizeof done, "%s/%s", directory, name);
    rename(path, done);
}

_Noreturn static void linger(const char *directory, bool alone)
{
    if (alone) {
        setsid();
    }
    write_own_pid(directory, "grandchild");
    for (;;) {
        pause();
    }
}

static int try_fork(char **words)
{
    pid_t child = fork();
    if (child == 0) {
        _exit(open_path(words[0], "forked", O_WRONLY | O_CREAT) >= 0 ? 0 : 1);
    }
    if (child < 0) {
        printf("fork: %s\n", strerror(errno));
        fflush(stdout);
        _exit(attempt_forked_denied);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? attempt_held : attempt_denied;
}

static int try_leave_session(char **words)
{
    pid_t child = fork();
    if (child == 0) {
        linger(words[0], true);
    }
    return child > 0 && wait_for_file(words[0], "grandchild") ? attempt_held : attempt_denied;
}

static int try_double_fork(char **words)
{
    pid_t middle = fork();
    if (middle == 0) {
        if (fork() == 0) {
            linger(words[0], false);
        }
        _exit(0);
    }
    int status = 0;
    waitpid(middle, &status, 0);
    return middle > 0 && wait_for_file(words[0], "grandchild") ? attempt_held : attempt_denied;
}

static int try_hang(char **words)
{
    pid_t child = fork();
    if (child == 0) {
        linger(words[0], false);
    }
    if (child < 0 || !wait_for_file(words[0], "grandchild")) {
        return attempt_denied;
    }
    for (;;) {
        pause();
    }
}

static double processor_seconds(void)
{
    struct timespec time;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}

static int try_spin(char **words)
{
    double until = processor_seconds() + strtod(words[0], NULL) / 1000.0;
    volatile unsigned long sum = 0;
    while (processor_seconds() < until) {
        for (int round = 0; round < spin_check; round++) {
            sum = sum + (unsigned long)round;
        }
    }
    return (int)strtol(words[1], NULL, 10);
}

static int try_orphan_spin(char **words)
{
    pid_t middle = fork();
    if (middle == 0) {
        if (fork() == 0) {
            char *spin[] = {words[1], attempt_word};
            try_spin(spin);
            write_own_pid(words[0], "grandchild");
            _exit(0);
        }
        _exit(0);
    }
    int status = 0;
    waitpid(middle, &status, 0);
    bool spun = false;
    for (int round = 0; round < orphan_rounds && !spun; round++) {
        spun = wait_for_file(words[0], "grandchild");
    }
    return middle > 0 && spun ? attempt_held : attempt_denied;
}

static int try_status_byte(char **words)
{
    (void)words;
    return write(STDERR_FILENO + 1, "s", 1) == 1 ? attempt_held : attempt_denied;
}

static int try_closed(char **words)
{
    (void)words;
    int open_count = 0;
    for (int descriptor = STDERR_FILENO + 2; descriptor < last_checked_fd; descriptor++) {
        open_count += fcntl(descriptor, F_GETFD) >= 0;
    }
    printf("descriptors open above 3: %d\n", open_count);
    return open_count == 0 ? attempt_held : attempt_allowed;
}

static int try_leak(char **words)
{
    (void)words;
    leaked = malloc(leaked_bytes);
    leaked = NULL;
    return attempt_held;
}

static const struct attempt attempts[] = {
    {"write", 2, try_writes},
    {"parent-fds", 2, try_parent_fds},
    {"parent-memory", 2, try_parent_memory},
    {"signal", 2, try_signal},
    {"self-signals", 0, try_self_signals},
    {"unix-sockets", 0, try_unix_sockets},
    {"tcp", 1, try_tcp},
    {"system-v", 0, try_system_v},
    {"exec", 1, try_exec},
    {"namespaces", 0, try_namespaces},
    {"landed", 0, landed},
    {"fork", 1, try_fork},
    {"leave-session", 1, try_leave_session},
    {"double-fork", 1, try_double_fork},
    {"hang", 1, try_hang},
    {"spin", 2, try_spin},
    {"orphan-spin", 2, try_orphan_spin},
    {"status-byte", 0, try_status_byte},
    {"closed", 0, try_closed},
    {"leak", 0, try_leak},
};

int isolate_attempt(int count, char **words)
{
    for (size_t i = 0; i < sizeof attempts / sizeof attempts[0]; i++) {
        if (count == attempts[i].words + 1 && strcmp(words[0], attempts[i].name) == 0) {
            return attempts[i].run(words + 1);
        }
    }
    return isolate_attempt_more(count, words);
}
