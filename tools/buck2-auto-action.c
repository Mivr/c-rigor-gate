#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/capability.h>
#include <linux/openat2.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "buck2-auto-isolate.h"

enum { text_capacity = 8192, path_capacity = 4096, operation_name_length = 36, uid_range = 1000000, clearing_passes = 100 };
enum { refusal_status = 126, missing_command_status = 127 };

static const char configuration_path[] = "/usr/local/etc/buck2-auto-action.conf";
static const char program_name[] = "buck2-auto-action";

struct configuration {
    char work_root[path_capacity];
    char uid_ledger[path_capacity];
    unsigned long first_uid;
    unsigned long worker_uid;
    unsigned long worker_gid;
    unsigned int settings_seen;
};

struct ownership {
    uid_t from_uid;
    uid_t to_uid;
    gid_t to_gid;
    int giving;
};

static volatile sig_atomic_t received_signal;

_Noreturn static void refuse(const char *reason)
{
    fprintf(stderr, "%s: %s\n", program_name, reason);
    _exit(refusal_status);
}

static int read_number(const char *text, unsigned long *number)
{
    char *end = NULL;
    errno = 0;
    unsigned long value = strtoul(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || text[0] < '0' || text[0] > '9') {
        return -1;
    }
    *number = value;
    return 0;
}

static int copy_path(char *destination, const char *source)
{
    size_t length = strlen(source);
    if (source[0] != '/' || length >= path_capacity) {
        return -1;
    }
    memcpy(destination, source, length + 1);
    return 0;
}

static int apply_setting(struct configuration *configuration, const char *name, const char *value)
{
    static const char *const names[] = {"work_root", "uid_ledger", "first_uid", "worker_uid", "worker_gid"};
    unsigned long *const numbers[] = {NULL, NULL, &configuration->first_uid, &configuration->worker_uid,
                                      &configuration->worker_gid};
    for (unsigned int index = 0; index < sizeof names / sizeof names[0]; index++) {
        if (strcmp(name, names[index]) != 0 || (configuration->settings_seen & (1u << index)) != 0) {
            continue;
        }
        configuration->settings_seen |= 1u << index;
        if (index < 2) {
            return copy_path(index == 0 ? configuration->work_root : configuration->uid_ledger, value);
        }
        return read_number(value, numbers[index]);
    }
    return -1;
}

static int parse_configuration(struct configuration *configuration, char *text)
{
    char *line_state = NULL;
    for (char *line = strtok_r(text, "\n", &line_state); line != NULL; line = strtok_r(NULL, "\n", &line_state)) {
        char *separator = strchr(line, ' ');
        if (separator == NULL) {
            return -1;
        }
        *separator = '\0';
        if (apply_setting(configuration, line, separator + 1) != 0) {
            return -1;
        }
    }
    return configuration->settings_seen == 31u ? 0 : -1;
}

static int range_is_safe(const struct configuration *configuration)
{
    unsigned long first = configuration->first_uid;
    unsigned long last = first + uid_range;
    int worker_inside = (configuration->worker_uid >= first && configuration->worker_uid < last) ||
                        (configuration->worker_gid >= first && configuration->worker_gid < last);
    return first != 0 && last <= 4294967294ul && !worker_inside;
}

static void read_configuration(struct configuration *configuration)
{
    static char text[text_capacity];
    int descriptor = open(configuration_path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0) {
        refuse("cannot open its configuration");
    }
    ssize_t length = read(descriptor, text, sizeof text - 1);
    close(descriptor);
    if (length <= 0 || (size_t)length == sizeof text - 1) {
        refuse("cannot read its configuration");
    }
    text[length] = '\0';
    memset(configuration, 0, sizeof *configuration);
    if (parse_configuration(configuration, text) != 0 || !range_is_safe(configuration)) {
        refuse("has a configuration it cannot use");
    }
}

static int operation_name_is_valid(const char *name)
{
    for (int index = 0; index < operation_name_length; index++) {
        char character = name[index];
        int dash_expected = index == 8 || index == 13 || index == 18 || index == 23;
        int hexadecimal = (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
        if (dash_expected ? character != '-' : !hexadecimal) {
            return 0;
        }
    }
    return name[operation_name_length] == '\0' || name[operation_name_length] == '/';
}

static void read_operation_path(const char *work_root, char *operation_path)
{
    static char working_directory[path_capacity];
    size_t root_length = strlen(work_root);
    if (getcwd(working_directory, sizeof working_directory) == NULL || strncmp(working_directory, work_root, root_length) != 0 ||
        working_directory[root_length] != '/' || strlen(working_directory + root_length + 1) < operation_name_length ||
        !operation_name_is_valid(working_directory + root_length + 1)) {
        refuse("does not run in an action's directory");
    }
    memcpy(operation_path, working_directory + root_length + 1, strlen(working_directory + root_length + 1) + 1);
}

static int open_beneath(int directory, const char *path, int flags)
{
    struct open_how how;
    memset(&how, 0, sizeof how);
    how.flags = (unsigned long long)(flags | O_CLOEXEC | O_NOFOLLOW);
    how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS | RESOLVE_NO_XDEV;
    return (int)syscall(SYS_openat2, directory, path, &how, sizeof how);
}

static int same_file(int descriptor, const char *path)
{
    struct stat first;
    struct stat second;
    return descriptor >= 0 && fstat(descriptor, &first) == 0 && stat(path, &second) == 0 && first.st_dev == second.st_dev &&
           first.st_ino == second.st_ino;
}

static void claim_operation(const struct configuration *configuration, const char *operation_name)
{
    char claims[path_capacity];
    memcpy(claims, configuration->uid_ledger, sizeof claims);
    char *slash = strrchr(claims, '/');
    *slash = '\0';
    int folder = slash == claims ? -1 : open(claims, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    int claim = folder < 0 ? -1 : openat(folder, operation_name, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    close(folder);
    if (claim < 0) {
        refuse("finds an action's directory that was claimed before");
    }
    close(claim);
}

static int open_operation(const struct configuration *configuration)
{
    static char operation_path[path_capacity];
    struct stat status;
    read_operation_path(configuration->work_root, operation_path);
    int root = open(configuration->work_root, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    int here = root < 0 || fchmod(root, 0711) != 0 ? -1 : open_beneath(root, operation_path, O_PATH | O_DIRECTORY);
    operation_path[operation_name_length] = '\0';
    int operation = same_file(here, ".") ? open_beneath(root, operation_path, O_RDONLY | O_DIRECTORY) : -1;
    close(root);
    close(here);
    if (operation < 0 || fstat(operation, &status) != 0 || status.st_uid != configuration->worker_uid) {
        refuse("finds an action's directory that is not the worker's, or reaches it through a link");
    }
    claim_operation(configuration, operation_path);
    return operation;
}

static uid_t claim_uid(const struct configuration *configuration)
{
    int ledger = open(configuration->uid_ledger, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    off_t claimed = ledger >= 0 && write(ledger, "u", 1) == 1 ? lseek(ledger, 0, SEEK_CUR) : -1;
    close(ledger);
    if (claimed < 1 || claimed > uid_range) {
        refuse("has no uid left for the action");
    }
    return (uid_t)(configuration->first_uid + (unsigned long)claimed - 1);
}

static mode_t readable_by_all(mode_t mode)
{
    mode_t readable = (mode & S_IRUSR) != 0 ? S_IRGRP | S_IROTH : 0;
    mode_t searchable = (mode & S_IXUSR) != 0 ? S_IXGRP | S_IXOTH : 0;
    return (mode & 0755) | readable | searchable;
}

static int change_mode(int node, const struct stat *status)
{
    mode_t mode = readable_by_all(status->st_mode);
    if (mode == (status->st_mode & 07777)) {
        return 0;
    }
    return (int)syscall(SYS_fchmodat2, node, "", mode, AT_EMPTY_PATH);
}

static int change_node(int node, const struct stat *status, const struct ownership *ownership)
{
    int owner_changes = !ownership->giving || S_ISDIR(status->st_mode);
    if (owner_changes && fchownat(node, "", ownership->to_uid, ownership->to_gid, AT_EMPTY_PATH) != 0) {
        return -1;
    }
    if (!S_ISREG(status->st_mode) && (ownership->giving || !S_ISDIR(status->st_mode))) {
        return 0;
    }
    return change_mode(node, status);
}

static int walk_entries(int directory, const struct ownership *ownership);

static int descend(int node, const struct ownership *ownership)
{
    int directory = openat(node, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory < 0) {
        return -1;
    }
    int result = walk_entries(directory, ownership);
    close(directory);
    return result;
}

static int visit_entry(int directory, const char *name, const struct ownership *ownership)
{
    struct stat status;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        return 0;
    }
    int node = openat(directory, name, O_PATH | O_NOFOLLOW | O_CLOEXEC);
    int result = node < 0 || fstat(node, &status) != 0 ? -1 : 0;
    if (result == 0 && (ownership->giving || status.st_uid == ownership->from_uid)) {
        result = change_node(node, &status, ownership);
        result = result == 0 && S_ISDIR(status.st_mode) ? descend(node, ownership) : result;
    }
    close(node);
    return result;
}

static int walk_entries(int directory, const struct ownership *ownership)
{
    _Alignas(struct dirent64) char listing[text_capacity];
    ssize_t length;
    int result = 0;
    while ((length = getdents64(directory, listing, sizeof listing)) > 0) {
        for (ssize_t offset = 0; offset < length;) {
            struct dirent64 *entry = (struct dirent64 *)(void *)(listing + offset);
            if (visit_entry(directory, entry->d_name, ownership) != 0) {
                result = -1;
            }
            offset += entry->d_reclen;
        }
    }
    return length < 0 ? -1 : result;
}

static int give_tree(int operation, const struct ownership *ownership)
{
    struct stat status;
    int owned = fstat(operation, &status) == 0 && (ownership->giving || status.st_uid == ownership->from_uid);
    if (!owned || fchown(operation, ownership->to_uid, ownership->to_gid) != 0 || (!ownership->giving && fchmod(operation, 0700) != 0)) {
        return -1;
    }
    return lseek(operation, 0, SEEK_SET) == 0 ? walk_entries(operation, ownership) : -1;
}

static int drop_bounding_set(void)
{
    for (int capability = 0; prctl(PR_CAPBSET_READ, capability, 0, 0, 0) >= 0; capability++) {
        if (prctl(PR_CAPBSET_DROP, capability, 0, 0, 0) != 0) {
            return -1;
        }
    }
    return prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0);
}

static int clear_capabilities(void)
{
    struct __user_cap_header_struct header = {_LINUX_CAPABILITY_VERSION_3, 0};
    struct __user_cap_data_struct data[_LINUX_CAPABILITY_U32S_3];
    memset(data, 0, sizeof data);
    return (int)syscall(SYS_capset, &header, data);
}

static int become(uid_t uid)
{
    if (drop_bounding_set() != 0 || setgroups(0, NULL) != 0 || setresgid(uid, uid, uid) != 0 ||
        setresuid(uid, uid, uid) != 0) {
        return -1;
    }
    return clear_capabilities() == 0 && prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 ? 0 : -1;
}

_Noreturn static void run_action(uid_t uid, const char *work_root, char **command)
{
    umask(022);
    if (isolate_action(work_root, uid) != 0 || become(uid) != 0 || confine_action() != 0) {
        refuse("cannot make the action its own user, network and IPC");
    }
    if (received_signal != 0) {
        _exit(128 + received_signal);
    }
    execvp(command[0], command);
    int failure = errno;
    fprintf(stderr, "%s: cannot run %s: %s\n", program_name, command[0], strerror(failure));
    _exit(failure == ENOENT ? missing_command_status : refusal_status);
}

static void signal_every_process(uid_t uid)
{
    pid_t killer = fork();
    if (killer == 0) {
        if (become(uid) == 0) {
            kill(-1, SIGKILL);
        }
        _exit(0);
    }
    while (killer > 0 && waitpid(killer, NULL, 0) < 0 && errno == EINTR) {
    }
}

static int status_owned_by(const char *text, uid_t uid)
{
    const char *state = strstr(text, "\nState:\t");
    const char *owner = strstr(text, "\nUid:\t");
    char *end = NULL;
    if (state == NULL || owner == NULL || state[8] == 'Z' || owner[6] < '0' || owner[6] > '9') {
        return 0;
    }
    unsigned long owner_uid = strtoul(owner + 6, &end, 10);
    return *end == '\t' && owner_uid == uid;
}

static int process_owned_by(int processes, const char *name, uid_t uid)
{
    char path[sizeof ((struct dirent64 *)0)->d_name + 8];
    char text[text_capacity];
    if (name[0] < '1' || name[0] > '9') {
        return 0;
    }
    snprintf(path, sizeof path, "%s/status", name);
    int descriptor = openat(processes, path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        return 0;
    }
    ssize_t length = read(descriptor, text + 1, sizeof text - 2);
    close(descriptor);
    if (length <= 0) {
        return 0;
    }
    text[0] = '\n';
    text[length + 1] = '\0';
    return status_owned_by(text, uid);
}

static int any_process_of(uid_t uid)
{
    _Alignas(struct dirent64) char listing[text_capacity];
    ssize_t length;
    int found = 0;
    int processes = open("/proc", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (processes < 0) {
        return 1;
    }
    while (!found && (length = getdents64(processes, listing, sizeof listing)) > 0) {
        for (ssize_t offset = 0; offset < length && !found;) {
            struct dirent64 *entry = (struct dirent64 *)(void *)(listing + offset);
            found = process_owned_by(processes, entry->d_name, uid);
            offset += entry->d_reclen;
        }
    }
    close(processes);
    return found;
}

static int clear_processes(uid_t uid)
{
    const struct timespec pause = {0, 20000000};
    for (int pass = 0; pass < clearing_passes; pass++) {
        if (!any_process_of(uid)) {
            return 0;
        }
        signal_every_process(uid);
        nanosleep(&pause, NULL);
    }
    return -1;
}

static void note_signal(int signal_number)
{
    received_signal = signal_number;
}

static void watch_signals(void)
{
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = note_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
}

static int wait_for_action(pid_t action, uid_t uid)
{
    int status = 0;
    if (received_signal != 0) {
        signal_every_process(uid);
    }
    while (waitpid(action, &status, 0) < 0) {
        if (errno != EINTR) {
            return refusal_status;
        }
        if (received_signal != 0) {
            signal_every_process(uid);
        }
    }
    if (received_signal != 0) {
        return 128 + received_signal;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

static int run_and_clear(int operation, uid_t uid, const struct configuration *configuration, char **command)
{
    const struct ownership returned = {uid, (uid_t)configuration->worker_uid, (gid_t)configuration->worker_gid, 0};
    watch_signals();
    pid_t action = fork();
    if (action < 0) {
        refuse("cannot start the action");
    }
    if (action == 0) {
        run_action(uid, configuration->work_root, command);
    }
    int code = wait_for_action(action, uid);
    if (clear_processes(uid) != 0) {
        refuse("cannot stop the action's processes");
    }
    if (give_tree(operation, &returned) != 0) {
        refuse("cannot take back the action's directory");
    }
    return code;
}

int main(int argument_count, char **arguments)
{
    struct configuration configuration;
    if (getauxval(AT_BASE) != 0 || getppid() != 1) {
        refuse("must be run by the worker's NativeLink directly, and linked statically");
    }
    if (argument_count < 2) {
        refuse("has no command");
    }
    read_configuration(&configuration);
    int operation = open_operation(&configuration);
    uid_t uid = claim_uid(&configuration);
    const struct ownership given = {0, uid, uid, 1};
    if (give_tree(operation, &given) != 0) {
        refuse("cannot give the action its directory");
    }
    return run_and_clear(operation, uid, &configuration, arguments + 1);
}
