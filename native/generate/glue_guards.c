#include "glue_guards.h"

#include "c_names.h"
#include "work.h"
#include "text_set.h"

static bool is_name_byte(char byte)
{
    return c_name_is_alphanumeric(byte) || byte == '_';
}

static bool is_standard(struct text name)
{
    static const char *const names[] = {"_Static_assert", "_Bool", "UINT32_MAX", "offsetof"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (text_is(name, names[i])) {
            return true;
        }
    }
    return c_name_is_keyword(name);
}

static size_t past_quoted(struct text code, size_t offset)
{
    char quote = code.bytes[offset];
    size_t next = offset + 1;
    while (next < code.length && code.bytes[next] != quote) {
        next += code.bytes[next] == '\\' ? 2 : 1;
    }
    return next + 1;
}

static size_t past_line(struct text code, size_t offset)
{
    size_t next = offset;
    while (next < code.length && code.bytes[next] != '\n') {
        next++;
    }
    return next;
}

static size_t past_word(struct arena *arena, struct text code, size_t offset, struct list *names)
{
    size_t next = offset;
    while (next < code.length && is_name_byte(code.bytes[next])) {
        next++;
    }
    struct text word = {code.bytes + offset, next - offset};
    if (!c_name_is_digit(word.bytes[0]) && !is_standard(word)) {
        list_add_text(arena, names, word);
    }
    return next;
}

static size_t past_token(struct arena *arena, struct text code, size_t offset, struct list *names)
{
    char byte = code.bytes[offset];
    if (byte == '#' && (offset == 0 || code.bytes[offset - 1] == '\n')) {
        return past_line(code, offset);
    }
    if (byte == '"' || byte == '\'') {
        return past_quoted(code, offset);
    }
    return is_name_byte(byte) ? past_word(arena, code, offset, names) : offset + 1;
}

static void collect(struct arena *arena, struct text code, struct list *names)
{
    size_t offset = 0;
    while (offset < code.length) {
        offset = past_token(arena, code, offset, names);
    }
}

void glue_add_guards(struct buffer *out, struct text header, struct text source)
{
    struct list names = {0};
    struct text_set spelled;
    collect(out->arena, header, &names);
    collect(out->arena, source, &names);
    text_set_build(out->arena, names.items, names.count, &spelled);
    buffer_add_byte(out, '\n');
    for (size_t i = 0; i < spelled.count; i++) {
        buffer_add_string(out, "#ifdef ");
        buffer_add_text(out, spelled.items[i]);
        buffer_add_string(out, "\n#error \"");
        buffer_add_text(out, spelled.items[i]);
        buffer_add_string(out, " is a macro, and the glue spells it\"\n#endif\n");
    }
}
