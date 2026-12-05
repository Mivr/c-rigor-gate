#include "sha256.h"
#include "sha256_blocks.h"

#include <stdio.h>
#include <string.h>

enum { LETTERS = 1000000 };

struct message {
    const char *name;
    struct text bytes;
    const char *digest;
};

static int failed = 0;

static void check(const char *name, const char *way, bool is_right)
{
    failed += !is_right;
    printf("%s - %s, %s\n", is_right ? "ok" : "not ok", name, way);
}

static struct text padded(struct arena *arena, struct text bytes)
{
    struct text out = {NULL, (bytes.length + 9 + 63) / 64 * 64};
    char *copy = arena_allocate(arena, out.length);
    memset(copy, 0, out.length);
    memcpy(copy, bytes.bytes, bytes.length);
    copy[bytes.length] = '\x80';
    for (size_t i = 0; i < 8; i++) {
        copy[out.length - 1 - i] = (char)(unsigned char)((bytes.length * 8) >> (8 * i));
    }
    out.bytes = copy;
    return out;
}

static bool is_digest(struct arena *arena, const struct message *message, void (*add)(uint32_t *state, const unsigned char *blocks, size_t count))
{
    uint32_t state[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    struct text blocks = padded(arena, message->bytes);
    struct buffer digest;
    buffer_start(&digest, arena);
    add(state, (const unsigned char *)blocks.bytes, blocks.length / 64);
    for (size_t i = 0; i < 8; i++) {
        buffer_add_hex(&digest, state[i], 8);
    }
    return text_is(buffer_text(&digest), message->digest);
}

int main(void)
{
    struct arena arena;
    arena_open(&arena);
    char *letters = arena_allocate(&arena, LETTERS);
    memset(letters, 'a', LETTERS);
    const struct message messages[] = {
        {"nothing", text_of(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {"one block", text_of("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"two blocks", text_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
        {"a million letters", {letters, LETTERS}, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"},
    };
    for (size_t i = 0; i < sizeof messages / sizeof messages[0]; i++) {
        check(messages[i].name, "as a program", text_is(sha256_text(&arena, messages[i].bytes), messages[i].digest));
        check(messages[i].name, "plain", is_digest(&arena, &messages[i], sha256_plain_blocks));
        check(messages[i].name, "with instructions", !sha256_has_instructions() || is_digest(&arena, &messages[i], sha256_instruction_blocks));
    }
    arena_close(&arena);
    return failed != 0;
}
