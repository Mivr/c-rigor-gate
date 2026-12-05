#include "sha256.h"

#include <stdio.h>

enum { ALPHABET_LENGTH = 1000, LETTERS = 1000000, PATTERN_LENGTH = 300 };

struct vector {
    size_t length;
    const char *digest;
};

static const struct vector alphabet_vectors[] = {
    {0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
    {1, "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb"},
    {55, "595615dbe4f0f407ae397d08b4c2cb870cb9b0e11937416f950c5160acf9c005"},
    {56, "784f623b787495078e93ff28a25b581df0584055a7e71d8cd90c454716b92f51"},
    {57, "808f0738aa4401bdee842e5a15a7baad5809f976d8eb6f9bd2683cebd2e8d671"},
    {63, "5ca3e1ef5207490eac01a795e5cc94d59582a5118bf9534665c8668d87aa647c"},
    {64, "2fcd5a0d60e4c941381fcc4e00a4bf8be422c3ddfafb93c809e8d1e2bfffae8e"},
    {65, "1b3cd1877ab2f2f19f7be001722554f336cb799df0329de0bb4c118dc6abc06d"},
    {119, "faef67da856d6fd9c8d12f9ed0a4fefd3cf0ce085ab43e2907418d457e3c354b"},
    {120, "c9512b08619c19fbb503c7da6b46ef20301e5f7a7a5f43989182398536f5c5c8"},
    {121, "6ce395ba6c616565668116ef1d4ab2894dd21b9c3e11e42ec5f57f77417fd623"},
    {127, "1b9907986f18ddc2b37e18be502d82d69d6e18bb9dff9e16f2aceea7d88cb933"},
    {128, "6c05be2c4268843ae47e68e611277ce62c02153f2f4d2e1e2a1a4b44f766cf74"},
    {129, "cd6bba8374324cbcc0c296b94f35299c0b9820393116358ac3afaf091a4955a5"},
    {1000, "915e53a44c18b19bb06ba5b3f5fcaf1dc4651e8404c63425cfc6174e74659d87"},
};

static int failed = 0;

static void check(const char *name, size_t length, bool is_right)
{
    failed += !is_right;
    printf("%s - %s, %zu bytes\n", is_right ? "ok" : "not ok", name, length);
}

static struct text filled(struct arena *arena, size_t length, struct text pattern)
{
    char *bytes = arena_allocate(arena, length + 1);
    for (size_t i = 0; i < length; i++) {
        bytes[i] = pattern.bytes[i % pattern.length];
    }
    return (struct text){bytes, length};
}

static void check_digest(struct arena *arena, const char *name, struct text input, const char *digest)
{
    check(name, input.length, text_is(sha256_text(arena, input), digest));
}

static void check_appended(struct arena *arena)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_string(&out, "sum:");
    sha256_hex(&out, text_of("abc"));
    check("after what the buffer holds", 3, text_is(buffer_text(&out), "sum:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
}

static void check_alphabet(struct arena *arena)
{
    struct text alphabet = filled(arena, ALPHABET_LENGTH, text_of("abcdefghijklmnopqrstuvwxyz"));
    for (size_t i = 0; i < sizeof alphabet_vectors / sizeof alphabet_vectors[0]; i++) {
        struct text prefix = {alphabet.bytes, alphabet_vectors[i].length};
        check_digest(arena, "the alphabet", prefix, alphabet_vectors[i].digest);
    }
}

int main(void)
{
    struct arena arena;
    arena_open(&arena);
    check_alphabet(&arena);
    check_digest(&arena, "abc", text_of("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check_digest(&arena, "two blocks", text_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
                 "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    check_digest(&arena, "NUL, 0xff and 0x80", filled(&arena, PATTERN_LENGTH, (struct text){"\0\xff\x80", 3}),
                 "50146d68ec876fe9ad7874a00bb7cccd2fdbe8a35b3623729cbe416f82f6f2a1");
    check_digest(&arena, "a million letters", filled(&arena, LETTERS, text_of("a")), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    check_appended(&arena);
    arena_close(&arena);
    return failed != 0;
}
