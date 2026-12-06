#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { fixture_units = 100, self_calls = 5, unit_bytes = 16, leak_seen_exit = 3 };

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size);
int fixture_runner(const unsigned char *data, size_t size) __asm__("_ZN6fuzzer6Fuzzer15ExecuteCallbackEPKhm");
void fixture_finish(void) __asm__("_ZN6fuzzer6Fuzzer18StaticExitCallbackEv");
int fixture_leak_check(void) __asm__("__lsan_do_recoverable_leak_check");

static volatile unsigned long fixture_total;
static volatile int fixture_leak_said;

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        fixture_total += data[i];
    }
    return 0;
}

int fixture_leak_check(void)
{
    return 1;
}

int fixture_runner(const unsigned char *data, size_t size)
{
    int result = LLVMFuzzerTestOneInput(data, size);
    if (size > 0 && data[0] == 'L') {
        fixture_leak_said = fixture_leak_said || fixture_leak_check() != 0;
    }
    return result;
}

void fixture_finish(void)
{
    if (fixture_leak_said) {
        _exit(leak_seen_exit);
    }
}

static void fixture_stay(void)
{
    for (;;) {
        pause();
    }
}

static void fixture_unit(int index, unsigned char *unit, size_t *size)
{
    bool leaking = index == 7 || index == 40 || index == 41;
    int written = snprintf((char *)unit, unit_bytes, leaking ? "LEAK%d" : "unit%d", index == 41 ? 7 : index);
    *size = written > 0 ? (size_t)written : 0;
}

int main(int count, char **words)
{
    unsigned char unit[unit_bytes];
    size_t size = 0;
    if (count > 1 && strcmp(words[1], "linger") == 0) {
        atexit(fixture_stay);
    }
    atexit(fixture_finish);
    for (int i = 0; i < fixture_units; i++) {
        fixture_unit(i, unit, &size);
        fixture_runner(unit, size);
    }
    for (int i = 0; i < self_calls; i++) {
        LLVMFuzzerTestOneInput(unit, size);
    }
    return 0;
}
