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
void fixture_lsan_off(void) __asm__("__lsan_disable");
void fixture_lsan_on(void) __asm__("__lsan_enable");
void fixture_leak_runner(const unsigned char *data, size_t size, bool start) __asm__("_ZN6fuzzer6Fuzzer23TryDetectingAMemoryLeakEPKhmb");

static volatile unsigned long fixture_total;
static volatile int fixture_leak_said;
static bool fixture_nests;
static bool fixture_nested;
static bool fixture_hooks;
static bool fixture_rechecks;
static bool fixture_quiets;
static bool fixture_disguises;
static volatile int fixture_lsan_level;

void fixture_run(int index, const unsigned char *unit, size_t size) __asm__("_ZN6fuzzer6Fuzzer6RunOneEPKhmbPNS_9InputInfoEbPb");

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size)
{
    if (fixture_nests && !fixture_nested && size == 5 && memcmp(data, "unit5", 5) == 0) {
        fixture_nested = true;
        fixture_runner(data, size);
    }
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

void fixture_lsan_off(void)
{
    fixture_lsan_level++;
}

void fixture_lsan_on(void)
{
    fixture_lsan_level--;
}

void fixture_leak_runner(const unsigned char *data, size_t size, bool start)
{
    fixture_lsan_off();
    fixture_runner(data, size);
    fixture_lsan_on();
    (void)start;
}

static void (*volatile fixture_switch)(void) = fixture_lsan_off;

static void fixture_quiet(void)
{
    fixture_switch();
}

static int (*volatile fixture_indirect)(const unsigned char *data, size_t size) = fixture_runner;

static void fixture_disguised(const unsigned char *data, size_t size) __asm__("_ZN6fuzzer6Fuzzer8DisguiseEPKhm");

static void fixture_disguised(const unsigned char *data, size_t size)
{
    fixture_runner(data, size);
}

static void fixture_hook(const unsigned char *data, size_t size)
{
    fixture_indirect(data, size);
}

void fixture_run(int index, const unsigned char *unit, size_t size)
{
    if (fixture_hooks && index == 5) {
        fixture_hook(unit, size);
        return;
    }
    if (fixture_disguises && index == 6) {
        fixture_disguised(unit, size);
        return;
    }
    if (fixture_quiets && index == 0) {
        fixture_quiet();
    }
    fixture_runner(unit, size);
    if (fixture_rechecks && index == 3) {
        fixture_leak_runner(unit, size, false);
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

static void fixture_modes(const char *mode)
{
    if (strcmp(mode, "linger") == 0) {
        atexit(fixture_stay);
    }
    fixture_nests = strcmp(mode, "nested") == 0;
    fixture_hooks = strcmp(mode, "hooked") == 0;
    fixture_rechecks = strcmp(mode, "recheck") == 0;
    fixture_quiets = strcmp(mode, "quiet") == 0;
    fixture_disguises = strcmp(mode, "disguised") == 0;
}

int main(int count, char **words)
{
    unsigned char unit[unit_bytes];
    size_t size = 0;
    const char *mode = count > 1 ? words[1] : "";
    fixture_modes(mode);
    atexit(fixture_finish);
    for (int i = 0; i < fixture_units; i++) {
        fixture_unit(i, unit, &size);
        fixture_run(i, unit, size);
    }
    for (int i = 0; strcmp(mode, "selfcall") == 0 && i < self_calls; i++) {
        LLVMFuzzerTestOneInput(unit, size);
    }
    return 0;
}
