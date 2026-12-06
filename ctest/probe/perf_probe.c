#define _GNU_SOURCE

#include <errno.h>
#include <linux/perf_event.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>

enum { WORK_ROUNDS = 100000 };

struct probe_result {
    int error_number;
    const char *why;
};

static int open_instruction_counter(void)
{
    struct perf_event_attr attributes;
    memset(&attributes, 0, sizeof attributes);
    attributes.type = PERF_TYPE_HARDWARE;
    attributes.size = sizeof attributes;
    attributes.config = PERF_COUNT_HW_INSTRUCTIONS;
    attributes.disabled = 1;
    attributes.exclude_kernel = 1;
    attributes.exclude_hv = 1;
    attributes.read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING;
    return (int)syscall(SYS_perf_event_open, &attributes, 0, -1, -1, 0);
}

static void fixed_work(void)
{
    volatile uint64_t total = 0;
    for (uint64_t round = 0; round < WORK_ROUNDS; round++) {
        total += round;
    }
}

static struct probe_result count_fixed_work(int counter)
{
    struct probe_result result = {0, NULL};
    uint64_t values[3] = {0, 0, 0};
    (void)ioctl(counter, PERF_EVENT_IOC_RESET, 0);
    (void)ioctl(counter, PERF_EVENT_IOC_ENABLE, 0);
    fixed_work();
    (void)ioctl(counter, PERF_EVENT_IOC_DISABLE, 0);
    if (read(counter, values, sizeof values) != (ssize_t)sizeof values) {
        result.error_number = EIO;
    } else if (values[1] != values[2] || values[1] == 0) {
        result.why = "multiplexed";
    } else if (values[0] == 0) {
        result.why = "nothing counted";
    }
    return result;
}

static struct probe_result probe_counter(void)
{
    struct probe_result result = {0, NULL};
    int counter = open_instruction_counter();
    if (counter < 0) {
        result.error_number = errno;
        return result;
    }
    result = count_fixed_work(counter);
    (void)close(counter);
    return result;
}

int main(void)
{
    struct probe_result result = probe_counter();
    int written = 0;
    if (result.error_number == 0 && result.why == NULL) {
        written = printf("{\"probe\":\"perf_event_open\",\"errno\":0}\n");
    } else if (result.why == NULL) {
        written = printf("{\"probe\":\"unavailable\",\"errno\":%d}\n", result.error_number);
    } else {
        written = printf("{\"probe\":\"unavailable\",\"errno\":%d,\"why\":\"%s\"}\n", result.error_number, result.why);
    }
    return written > 0 && fflush(stdout) == 0 ? 0 : 2;
}
