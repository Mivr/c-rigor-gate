#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { block_bytes = 64, schedule_words = 80, state_words = 5, length_bytes = 8, last_room = 56, word_bits = 32 };

static const uint32_t start_state[state_words] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};

static uint32_t rotate(uint32_t value, unsigned bits)
{
    return (value << bits) | (value >> (word_bits - bits));
}

static uint32_t round_mix(int round, uint32_t second, uint32_t third, uint32_t fourth)
{
    if (round < 20) {
        return ((second & third) | (~second & fourth)) + 0x5A827999u;
    }
    if (round < 40) {
        return (second ^ third ^ fourth) + 0x6ED9EBA1u;
    }
    if (round < 60) {
        return ((second & third) | (second & fourth) | (third & fourth)) + 0x8F1BBCDCu;
    }
    return (second ^ third ^ fourth) + 0xCA62C1D6u;
}

static void schedule(const unsigned char *block, uint32_t *words)
{
    for (int i = 0; i < 16; i++) {
        const unsigned char *place = block + 4 * i;
        words[i] = (uint32_t)place[0] << 24 | (uint32_t)place[1] << 16 | (uint32_t)place[2] << 8 | (uint32_t)place[3];
    }
    for (int i = 16; i < schedule_words; i++) {
        words[i] = rotate(words[i - 3] ^ words[i - 8] ^ words[i - 14] ^ words[i - 16], 1);
    }
}

static void compress(uint32_t *state, const unsigned char *block)
{
    uint32_t words[schedule_words];
    uint32_t work[state_words];
    memcpy(work, state, sizeof work);
    schedule(block, words);
    for (int i = 0; i < schedule_words; i++) {
        uint32_t next = rotate(work[0], 5) + round_mix(i, work[1], work[2], work[3]) + work[4] + words[i];
        work[4] = work[3];
        work[3] = work[2];
        work[2] = rotate(work[1], 30);
        work[1] = work[0];
        work[0] = next;
    }
    for (int i = 0; i < state_words; i++) {
        state[i] += work[i];
    }
}

static size_t pad_tail(struct text data, size_t whole, unsigned char *tail)
{
    size_t rest = data.length - whole;
    memcpy(tail, data.bytes + whole, rest);
    tail[rest] = 0x80;
    size_t tail_length = rest < last_room ? block_bytes : 2 * block_bytes;
    uint64_t bits = (uint64_t)data.length * 8u;
    for (unsigned i = 0; i < length_bytes; i++) {
        tail[tail_length - 1 - i] = (unsigned char)(bits >> (8u * i));
    }
    return tail_length;
}

void fuzz_sha1_hex(struct text data, char *hex)
{
    uint32_t state[state_words];
    unsigned char tail[2 * block_bytes];
    memcpy(state, start_state, sizeof state);
    memset(tail, 0, sizeof tail);
    size_t whole = data.length / block_bytes * block_bytes;
    for (size_t offset = 0; offset < whole; offset += block_bytes) {
        compress(state, (const unsigned char *)data.bytes + offset);
    }
    size_t tail_length = pad_tail(data, whole, tail);
    for (size_t offset = 0; offset < tail_length; offset += block_bytes) {
        compress(state, tail + offset);
    }
    for (int i = 0; i < state_words; i++) {
        snprintf(hex + 8 * i, 9, "%08x", state[i]);
    }
}
