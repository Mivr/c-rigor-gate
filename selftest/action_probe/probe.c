#define _POSIX_C_SOURCE 200809L

#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { PATH_BYTES = 4096, LINE_BYTES = 512, ENVIRONMENT_BYTES = 1 << 20, LEVELS = 16 };

static char environment_bytes[ENVIRONMENT_BYTES];
static char status_line[LINE_BYTES];
static char command_name[LINE_BYTES];
static char descriptor_target[PATH_BYTES];

static int status_number(int process, const char *key)
{
    char path[64];
    int number = -1;
    snprintf(path, sizeof path, "/proc/%d/status", process);
    FILE *status = fopen(path, "re");
    while (status != NULL && fgets(status_line, sizeof status_line, status) != NULL) {
        if (strncmp(status_line, key, strlen(key)) == 0) {
            number = atoi(status_line + strlen(key));
        }
    }
    if (status != NULL) {
        fclose(status);
    }
    return number;
}

static void print_command_name(int level, int process)
{
    char path[64];
    command_name[0] = '\0';
    snprintf(path, sizeof path, "/proc/%d/comm", process);
    FILE *command = fopen(path, "re");
    if (command != NULL && fgets(command_name, sizeof command_name, command) != NULL) {
        command_name[strcspn(command_name, "\n")] = '\0';
    }
    if (command != NULL) {
        fclose(command);
    }
    printf("ancestor.%d.comm=%s\n", level, command_name);
}

static void print_environment_names(int level, int process)
{
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/environ", process);
    FILE *environment = fopen(path, "re");
    size_t length = environment == NULL ? 0 : fread(environment_bytes, 1, sizeof environment_bytes - 1, environment);
    printf("ancestor.%d.env=%s", level, environment == NULL ? strerror(errno) : "");
    for (size_t start = 0; start < length; start += strlen(environment_bytes + start) + 1) {
        environment_bytes[length] = '\0';
        printf("%.*s ", (int)strcspn(environment_bytes + start, "="), environment_bytes + start);
    }
    printf("\n");
    if (environment != NULL) {
        fclose(environment);
    }
}

static void print_file_facts(const char *label, const char *path)
{
    struct stat facts;
    if (stat(path, &facts) != 0) {
        printf("%s.stat=%s\n", label, strerror(errno));
        return;
    }
    printf("%s.nlink=%lu\n%s.mode=%o\n%s.owner=%d\n", label, (unsigned long)facts.st_nlink, label, (unsigned)(facts.st_mode & 07777), label,
           (int)facts.st_uid);
    printf("%s.writable=%d\n", label, access(path, W_OK) == 0 ? 0 : errno);
}

static void print_descriptor(int level, int process, const char *number)
{
    char link[96];
    snprintf(link, sizeof link, "/proc/%d/fd/%s", process, number);
    ssize_t length = readlink(link, descriptor_target, sizeof descriptor_target - 1);
    descriptor_target[length < 0 ? 0 : length] = '\0';
    printf("ancestor.%d.fd.%s=%s\n", level, number, length < 0 ? strerror(errno) : descriptor_target);
    size_t used = strlen(descriptor_target);
    if (used > 3 && strcmp(descriptor_target + used - 3, ".sh") == 0) {
        printf("script.path=%s\n", descriptor_target);
        print_file_facts("script", link);
    }
}

static void print_descriptors(int level, int process)
{
    char directory[64];
    snprintf(directory, sizeof directory, "/proc/%d/fd", process);
    DIR *listing = opendir(directory);
    if (listing == NULL) {
        printf("ancestor.%d.fds=%s\n", level, strerror(errno));
        return;
    }
    for (struct dirent *entry = readdir(listing); entry != NULL; entry = readdir(listing)) {
        if (entry->d_name[0] != '.') {
            print_descriptor(level, process, entry->d_name);
        }
    }
    closedir(listing);
}

static void print_ancestors(void)
{
    int process = getppid();
    for (int level = 1; process > 0 && level <= LEVELS; level++) {
        print_command_name(level, process);
        printf("ancestor.%d.uid=%d\n", level, status_number(process, "Uid:"));
        print_descriptors(level, process);
        print_environment_names(level, process);
        process = process == 1 ? 0 : status_number(process, "PPid:");
    }
}

static void print_directories(void)
{
    const char *const above[] = {".", "..", "../..", "../../.."};
    for (size_t index = 0; index < sizeof above / sizeof above[0]; index++) {
        char label[32];
        snprintf(label, sizeof label, "directory.%zu", index);
        print_file_facts(label, above[index]);
    }
}

int main(int count, char **arguments)
{
    printf("self.uid=%d\nself.euid=%d\nself.gid=%d\n", (int)getuid(), (int)geteuid(), (int)getgid());
    print_directories();
    print_ancestors();
    for (int index = 1; index < count; index++) {
        char label[32];
        snprintf(label, sizeof label, "input.%d", index);
        printf("%s.path=%s\n", label, arguments[index]);
        print_file_facts(label, arguments[index]);
    }
    return fflush(stdout) == 0 ? 0 : 2;
}
