#include "catalog_chain.h"

#include "sha256.h"

enum { DIGEST_BYTES = 32, HEX_LETTER_VALUE = 10, NIBBLE_BITS = 4 };

static unsigned nibble(char symbol)
{
    return symbol <= '9' ? (unsigned)(symbol - '0') : (unsigned)(symbol - 'a' + HEX_LETTER_VALUE);
}

bool catalog_is_digest(struct text hex)
{
    if (hex.length != 2 * DIGEST_BYTES) {
        return false;
    }
    for (size_t i = 0; i < hex.length; i++) {
        bool digit = hex.bytes[i] >= '0' && hex.bytes[i] <= '9';
        bool letter = hex.bytes[i] >= 'a' && hex.bytes[i] <= 'f';
        if (!digit && !letter) {
            return false;
        }
    }
    return true;
}

static void add_digest(struct buffer *joined, struct text hex)
{
    for (size_t i = 0; i + 1 < hex.length; i += 2) {
        buffer_add_byte(joined, (char)(nibble(hex.bytes[i]) << NIBBLE_BITS | nibble(hex.bytes[i + 1])));
    }
}

struct text catalog_chain_start(struct arena *arena, struct text scope)
{
    return sha256_text(arena, scope);
}

struct text catalog_chain_next(struct arena *arena, struct text previous, struct text entry_hash)
{
    if (!catalog_is_digest(previous) || !catalog_is_digest(entry_hash)) {
        return (struct text){NULL, 0};
    }
    struct buffer joined;
    buffer_start(&joined, arena);
    add_digest(&joined, previous);
    add_digest(&joined, entry_hash);
    return sha256_text(arena, buffer_text(&joined));
}
