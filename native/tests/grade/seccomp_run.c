#include <errno.h>
#include <limits.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <unistd.h>

enum { MOST_RULES = 4096, REFUSED = 1, USAGE = 2, NOT_STARTED = 127, DECIMAL = 10 };

union filter_bytes {
    struct sock_filter rules[MOST_RULES];
    unsigned char raw[sizeof(struct sock_filter) * MOST_RULES];
};

static size_t read_rules(int source, union filter_bytes *filter)
{
    size_t have = 0;
    ssize_t got = 1;
    while (got > 0 && have < sizeof filter->raw) {
        got = read(source, filter->raw + have, sizeof filter->raw - have);
        have += got > 0 ? (size_t)got : 0;
    }
    if (got < 0 || have % sizeof filter->rules[0] != 0) {
        return 0;
    }
    return have / sizeof filter->rules[0];
}

static int install(int source)
{
    static union filter_bytes filter;
    size_t count = read_rules(source, &filter);
    struct sock_fprog program = {.len = (unsigned short)count, .filter = filter.rules};
    if (count == 0) {
        fputs("seccomp_run: no whole filter on that descriptor\n", stderr);
        return REFUSED;
    }
    if (prctl(PR_SET_NO_NEW_PRIVS, 1L, 0L, 0L, 0L) != 0 || prctl(PR_SET_SECCOMP, (long)SECCOMP_MODE_FILTER, &program) != 0) {
        fprintf(stderr, "seccomp_run: the filter is not set: %s\n", strerror(errno));
        return REFUSED;
    }
    return 0;
}

static int descriptor(const char *word)
{
    char *end = NULL;
    long value = strtol(word, &end, DECIMAL);
    return end != word && *end == '\0' && value >= 0 && value <= INT_MAX ? (int)value : -1;
}

int main(int count, char **words)
{
    int source = count >= 3 ? descriptor(words[1]) : -1;
    if (source < 0) {
        fputs("usage: seccomp_run FD COMMAND [ARGUMENT...]: COMMAND under the seccomp filter (BPF) read from FD\n", stderr);
        return USAGE;
    }
    if (install(source) != 0) {
        return REFUSED;
    }
    close(source);
    execvp(words[2], words + 2);
    fprintf(stderr, "seccomp_run: %s: %s\n", words[2], strerror(errno));
    return NOT_STARTED;
}
