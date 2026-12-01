#ifndef RIGOR_SHA256_BLOCKS_H
#define RIGOR_SHA256_BLOCKS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern const uint32_t sha256_constants[64];

bool sha256_has_instructions(void);
void sha256_plain_blocks(uint32_t *state, const unsigned char *blocks, size_t count);
void sha256_instruction_blocks(uint32_t *state, const unsigned char *blocks, size_t count);

#endif
