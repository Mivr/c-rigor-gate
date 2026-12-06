#include <stdint.h>

void __sanitizer_cov_8bit_counters_init(char *start, char *end);
void __sanitizer_cov_pcs_init(const uintptr_t *start, const uintptr_t *end);
int growth_plain(int value);
int growth_forked(int value);
int growth_threaded(int value);

static volatile int growth_sink;

void __sanitizer_cov_8bit_counters_init(char *start, char *end)
{
    growth_sink += start != end;
}

void __sanitizer_cov_pcs_init(const uintptr_t *start, const uintptr_t *end)
{
    growth_sink += start != end;
}

__attribute__((noinline)) int growth_plain(int value)
{
    if (value > growth_sink) {
        growth_sink += value;
    }
    return growth_sink;
}

__attribute__((noinline)) int growth_forked(int value)
{
    if (value > growth_sink) {
        growth_sink -= value;
    }
    return growth_sink;
}

__attribute__((noinline)) int growth_threaded(int value)
{
    if (value > growth_sink) {
        growth_sink ^= value;
    }
    return growth_sink;
}
