#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>

enum { fixture_units = 100, self_calls = 5, unit_bytes = 16, leak_seen_exit = 3, state_index = 10, hook_slots = 10, region_words = 6, region_count = 2 };

enum { libfuzzer_timeout_exit = 70 };

enum { chunk_count = 3, chunk_bytes = 32, header_bytes = 16, chunk_allocated = 2, chunk_quarantined = 3, ignored_bits = 0x0c, reachable_bits = 0x09 };

enum { fuzzer_words = 32, fuzzer_runs_word = 5, fuzzer_option_word = 26, more_runs = 7 };

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size);
int fixture_runner(const unsigned char *data, size_t size) __asm__("_ZN6fuzzer6Fuzzer15ExecuteCallbackEPKhm");
void fixture_finish(void) __asm__("_ZN6fuzzer6Fuzzer18StaticExitCallbackEv");
int fixture_leak_check(void) __asm__("__lsan_do_recoverable_leak_check");
void fixture_lsan_off(void) __asm__("__lsan_disable");
void fixture_lsan_on(void) __asm__("__lsan_enable");
void fixture_leak_runner(const unsigned char *data, size_t size, bool start) __asm__("_ZN6fuzzer6Fuzzer23TryDetectingAMemoryLeakEPKhmb");
void fixture_lock(void) __asm__("_ZN6__lsan13LockAllocatorEv");
void fixture_unlock(void) __asm__("_ZN6__lsan15UnlockAllocatorEv");
void fixture_each_chunk(void (*callback)(unsigned long chunk, void *argument), void *argument) __asm__("_ZN6__lsan12ForEachChunkEPFvmPvES0_");
unsigned long fixture_user_begin(unsigned long chunk) __asm__("_ZN6__lsan12GetUserBeginEm");

static volatile unsigned long fixture_total;
static volatile int fixture_leak_said;
static bool fixture_nests;
static bool fixture_nested;
static bool fixture_hooks;
static bool fixture_rechecks;
static bool fixture_quiets;
static bool fixture_disguises;
static volatile int fixture_lsan_level;
static bool fixture_leaks_at_exit;
static const char *fixture_mode = "";
static volatile bool fixture_locked;
static volatile bool fixture_walked;
static volatile unsigned long fixture_spins;
static volatile void *fixture_held_block;
static bool fixture_holds;
static unsigned char fixture_held_bytes[header_bytes];
static volatile unsigned char fixture_chunks[chunk_count][chunk_bytes];
static volatile unsigned long fixture_fuzzer_words[fuzzer_words];
__attribute__((used)) static volatile unsigned long *fixture_fuzzer __asm__("_ZN6fuzzerL1FE") = fixture_fuzzer_words;

_Thread_local int fixture_before = 7;
_Thread_local int fixture_disable_count __asm__("_ZN6__lsan15disable_counterE") = 0;
_Thread_local int fixture_after = 9;
static void (*volatile fixture_hook_slots[hook_slots])(void) __asm__("_ZN11__sanitizerL7MFHooksE");
static volatile unsigned int fixture_placeholder[region_words] __asm__("_ZZN6__lsanL20GetRootRegionsLockedEvE11placeholder");
static volatile unsigned int *volatile fixture_regions __asm__("_ZZN6__lsanL20GetRootRegionsLockedEvE7regions");

void fixture_run(int index, const unsigned char *unit, size_t size) __asm__("_ZN6fuzzer6Fuzzer6RunOneEPKhmbPNS_9InputInfoEbPb");
static bool fixture_hangs;
static bool fixture_times_out;

static void fixture_tenth(const unsigned char *data, size_t size)
{
    bool tenth = size == 6 && memcmp(data, "unit10", 6) == 0;
    if (fixture_times_out && tenth) {
        _exit(libfuzzer_timeout_exit);
    }
    while (fixture_hangs && tenth) {
        fixture_total++;
    }
}

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size)
{
    fixture_tenth(data, size);
    if (fixture_nests && !fixture_nested && size == 5 && memcmp(data, "unit5", 5) == 0) {
        fixture_nested = true;
        fixture_runner(data, size);
    }
    for (size_t i = 0; i < size; i++) {
        fixture_total += data[i];
    }
    return 0;
}

void fixture_lock(void)
{
    fixture_locked = true;
}

void fixture_unlock(void)
{
    fixture_locked = false;
}

void fixture_each_chunk(void (*callback)(unsigned long chunk, void *argument), void *argument)
{
    fixture_walked = fixture_locked;
    for (int i = 0; i < chunk_count; i++) {
        callback((unsigned long)fixture_chunks[i], argument);
    }
}

unsigned long fixture_user_begin(unsigned long chunk)
{
    return chunk + header_bytes;
}

static bool fixture_chunk_leaked(void)
{
    for (int i = 0; i < chunk_count; i++) {
        bool allocated = fixture_chunks[i][0] == chunk_allocated;
        if (allocated && (fixture_chunks[i][1] & ignored_bits) >> 2 < 2) {
            return true;
        }
    }
    return false;
}

static void *fixture_holder(void *argument)
{
    volatile void *only = argument;
    for (;;) {
        fixture_spins++;
        fixture_held_block = only;
    }
    return NULL;
}

static void *fixture_racer(void *argument)
{
    (void)argument;
    for (;;) {
        fixture_spins++;
        fixture_chunks[0][0] = chunk_allocated;
        fixture_chunks[0][1] = ignored_bits;
    }
    return NULL;
}

static int fixture_thread_count(void)
{
    DIR *tasks = opendir("/proc/self/task");
    int count = 0;
    struct dirent *entry = NULL;
    while (tasks != NULL && (entry = readdir(tasks)) != NULL) {
        count += entry->d_name[0] != '.' ? 1 : 0;
    }
    if (tasks != NULL) {
        closedir(tasks);
    }
    return count;
}

static bool fixture_others_held(void)
{
    if (!fixture_holds) {
        return true;
    }
    unsigned long before = fixture_spins;
    struct timespec moment = {0, 50000000};
    nanosleep(&moment, NULL);
    return fixture_spins == before && fixture_thread_count() > 1;
}

static bool fixture_walk_sound(void)
{
    bool others = fixture_chunks[1][1] == reachable_bits && fixture_chunks[2][1] == ignored_bits;
    bool state = !fixture_locked && fixture_disable_count == 0 && fixture_regions == NULL;
    return others && state && fixture_others_held();
}

int fixture_leak_check(void)
{
    if (fixture_walked && !fixture_walk_sound()) {
        return 2;
    }
    return fixture_leaks_at_exit || fixture_chunk_leaked() ? 1 : 0;
}

int fixture_runner(const unsigned char *data, size_t size)
{
    __asm__ volatile(".fill 160, 1, 0x90");
    fixture_fuzzer_words[fuzzer_runs_word]++;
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
    fixture_disable_count++;
}

void fixture_lsan_on(void)
{
    fixture_lsan_level--;
    fixture_disable_count--;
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

static void fixture_quit(void)
{
    _exit(0);
}

static void fixture_window(void)
{
    fixture_disable_count++;
    fixture_chunks[0][0] = chunk_allocated;
    fixture_chunks[0][1] = ignored_bits;
    fixture_disable_count--;
}

static void fixture_state(int index)
{
    if (index != state_index) {
        return;
    }
    if (strcmp(fixture_mode, "tls") == 0) {
        fixture_disable_count = 1;
    }
    if (strcmp(fixture_mode, "region") == 0) {
        fixture_placeholder[region_count] = 1;
        fixture_regions = fixture_placeholder;
    }
    if (strcmp(fixture_mode, "hookset") == 0) {
        fixture_hook_slots[0] = fixture_quit;
    }
    if (strcmp(fixture_mode, "exitearly") == 0) {
        atexit(fixture_quit);
    }
    if (strcmp(fixture_mode, "window") == 0) {
        fixture_window();
    }
}

void fixture_run(int index, const unsigned char *unit, size_t size)
{
    fixture_state(index);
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

static void fixture_started(bool racing)
{
    pthread_t holder;
    pthread_create(&holder, NULL, racing ? fixture_racer : fixture_holder, fixture_held_bytes);
    struct timespec moment = {0, 1000000};
    while (fixture_spins == 0) {
        nanosleep(&moment, NULL);
    }
}

static void fixture_modes(const char *mode)
{
    fixture_mode = mode;
    fixture_fuzzer_words[fuzzer_option_word] = strcmp(mode, "layout") == 0 ? fixture_units + 1 : fixture_units;
    fixture_leaks_at_exit = strcmp(mode, "leakexit") == 0;
    if (strcmp(mode, "linger") == 0) {
        atexit(fixture_stay);
    }
    fixture_nests = strcmp(mode, "nested") == 0;
    fixture_hangs = strcmp(mode, "hang") == 0 || strcmp(mode, "starved") == 0;
    if (strcmp(mode, "timeout") == 0) {
        fixture_times_out = true;
    }
    fixture_hooks = strcmp(mode, "hooked") == 0;
    fixture_rechecks = strcmp(mode, "recheck") == 0;
    fixture_quiets = strcmp(mode, "quiet") == 0;
    fixture_disguises = strcmp(mode, "disguised") == 0;
    bool racing = strcmp(mode, "racer") == 0;
    fixture_holds = racing || strcmp(mode, "held") == 0;
    if (fixture_holds) {
        fixture_started(racing);
    }
}

static void fixture_chunks_set(void)
{
    fixture_chunks[1][0] = chunk_allocated;
    fixture_chunks[1][1] = reachable_bits;
    fixture_chunks[2][0] = chunk_quarantined;
    fixture_chunks[2][1] = ignored_bits;
}

static bool fixture_replay_only(const char *mode)
{
    bool only = strcmp(mode, "-runs=0") == 0;
    if (only) {
        fputs("INITED cov: 2 ft: 2 corpus: 0/0b exec/s: 0 rss: 30Mb\nreplay: 0 of 0 corpus files\n", stderr);
    }
    return only;
}

static void fixture_counted(const char *mode)
{
    if (strcmp(mode, "fewer") == 0) {
        fixture_fuzzer_words[fuzzer_runs_word]--;
    }
    if (strcmp(mode, "more") == 0) {
        fixture_fuzzer_words[fuzzer_runs_word] += more_runs;
    }
}

int main(int count, char **words)
{
    unsigned char unit[unit_bytes];
    size_t size = 0;
    const char *mode = count > 1 ? words[1] : "";
    if (fixture_replay_only(mode)) {
        return 0;
    }
    fixture_chunks_set();
    fixture_modes(mode);
    atexit(fixture_finish);
    for (int i = 0; i < fixture_units; i++) {
        fixture_unit(i, unit, &size);
        fixture_run(i, unit, size);
    }
    for (int i = 0; strcmp(mode, "selfcall") == 0 && i < self_calls; i++) {
        LLVMFuzzerTestOneInput(unit, size);
    }
    fixture_counted(mode);
    return 0;
}
