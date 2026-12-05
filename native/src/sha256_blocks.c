#include "sha256_blocks.h"

#if defined(__x86_64__)

#include <cpuid.h>
#include <immintrin.h>

enum { FEATURE_LEAF = 7, SHA_BIT = 29, SHUFFLE_BIT = 9, BLEND_BIT = 19 };
enum support { UNKNOWN, MISSING, PRESENT };

static __m128i next_words(__m128i *words, unsigned group, const unsigned char *block) __attribute__((target("sha,sse4.1,ssse3")));
static void one_block(__m128i *halves, const unsigned char *block) __attribute__((target("sha,sse4.1,ssse3")));
void sha256_instruction_blocks(uint32_t *state, const unsigned char *blocks, size_t count) __attribute__((target("sha,sse4.1,ssse3")));

static bool ask_processor(void)
{
    unsigned first = 0;
    unsigned second = 0;
    unsigned third = 0;
    unsigned fourth = 0;
    if (__get_cpuid_count(FEATURE_LEAF, 0, &first, &second, &third, &fourth) == 0 || ((second >> SHA_BIT) & 1) == 0) {
        return false;
    }
    return __get_cpuid(1, &first, &second, &third, &fourth) != 0 && ((third >> SHUFFLE_BIT) & (third >> BLEND_BIT) & 1) != 0;
}

bool sha256_has_instructions(void)
{
    static enum support support = UNKNOWN;
    if (support == UNKNOWN) {
        support = ask_processor() ? PRESENT : MISSING;
    }
    return support == PRESENT;
}

static __m128i next_words(__m128i *words, unsigned group, const unsigned char *block)
{
    const __m128i swap = _mm_set_epi64x(0x0c0d0e0f08090a0b, 0x0405060700010203);
    if (group < 4) {
        words[group] = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(const void *)(block + (size_t)group * 16)), swap);
        return words[group];
    }
    __m128i last = words[(group + 3) & 3];
    __m128i mixed = _mm_sha256msg1_epu32(words[group & 3], words[(group + 1) & 3]);
    mixed = _mm_add_epi32(mixed, _mm_alignr_epi8(last, words[(group + 2) & 3], 4));
    words[group & 3] = _mm_sha256msg2_epu32(mixed, last);
    return words[group & 3];
}

static void one_block(__m128i *halves, const unsigned char *block)
{
    __m128i words[4];
    __m128i high = halves[0];
    __m128i low = halves[1];
    for (unsigned group = 0; group < 16; group++) {
        const __m128i *constants = (const __m128i *)(const void *)(sha256_constants + (size_t)group * 4);
        __m128i input = _mm_add_epi32(next_words(words, group, block), _mm_loadu_si128(constants));
        low = _mm_sha256rnds2_epu32(low, high, input);
        high = _mm_sha256rnds2_epu32(high, low, _mm_shuffle_epi32(input, 0x0E));
    }
    halves[0] = _mm_add_epi32(halves[0], high);
    halves[1] = _mm_add_epi32(halves[1], low);
}

void sha256_instruction_blocks(uint32_t *state, const unsigned char *blocks, size_t count)
{
    __m128i halves[2];
    __m128i first = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i *)(const void *)state), 0xB1);
    __m128i second = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i *)(const void *)(state + 4)), 0x1B);
    halves[0] = _mm_alignr_epi8(first, second, 8);
    halves[1] = _mm_blend_epi16(second, first, 0xF0);
    for (size_t i = 0; i < count; i++) {
        one_block(halves, blocks + i * 64);
    }
    first = _mm_shuffle_epi32(halves[0], 0x1B);
    second = _mm_shuffle_epi32(halves[1], 0xB1);
    _mm_storeu_si128((__m128i *)(void *)state, _mm_blend_epi16(first, second, 0xF0));
    _mm_storeu_si128((__m128i *)(void *)(state + 4), _mm_alignr_epi8(second, first, 8));
}

#else

bool sha256_has_instructions(void)
{
    return false;
}

void sha256_instruction_blocks(uint32_t *state, const unsigned char *blocks, size_t count)
{
    (void)state;
    (void)blocks;
    (void)count;
}

#endif
