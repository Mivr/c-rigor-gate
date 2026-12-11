#include "sha256.h"

#include "mbedtls/sha256.h"

#include <stdio.h>
#include <stdlib.h>

enum { DIGEST_BYTES = 32, DIGEST_FAILED_EXIT = 2 };

static void digest_of(struct text data, unsigned char *digest)
{
    if (mbedtls_sha256((const unsigned char *)data.bytes, data.length, digest, 0) != 0) {
        fputs("rigor: internal error: sha256 failed\n", stderr);
        exit(DIGEST_FAILED_EXIT);
    }
}

void sha256_hex(struct buffer *out, struct text data)
{
    unsigned char digest[DIGEST_BYTES];
    digest_of(data, digest);
    for (size_t position = 0; position < DIGEST_BYTES; position++) {
        buffer_add_hex(out, digest[position], 2);
    }
}

struct text sha256_text(struct arena *arena, struct text data)
{
    struct buffer digest;
    buffer_start(&digest, arena);
    sha256_hex(&digest, data);
    return buffer_text(&digest);
}
