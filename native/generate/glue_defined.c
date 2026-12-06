#include "glue_defined.h"

#include "buffer.h"
#include "c_names.h"
#include "glue_words.h"
#include "text_set.h"

static bool is_name_byte(char byte)
{
    return c_name_is_alphanumeric(byte) || byte == '_';
}

static size_t declarator_end(struct text line)
{
    size_t end = 0;
    while (end < line.length && line.bytes[end] != '(' && line.bytes[end] != '[' && line.bytes[end] != '=' && line.bytes[end] != ';') {
        end++;
    }
    while (end > 0 && line.bytes[end - 1] == ' ') {
        end--;
    }
    return end;
}

static struct text defined_name(struct text line, struct text start)
{
    size_t end = declarator_end(line);
    size_t begin = end;
    while (begin > 0 && is_name_byte(line.bytes[begin - 1])) {
        begin--;
    }
    struct text name = {line.bytes + begin, end - begin};
    return text_starts_with(name, start) ? name : (struct text){"", 0};
}

static bool is_top_level(struct text line)
{
    return line.length > 0 && c_name_is_alphanumeric(line.bytes[0]) && !text_starts_with(line, text_of("_Static_assert"));
}

static struct text prefix_of(const struct glue_module *module)
{
    struct buffer out;
    buffer_start(&out, module->work.arena);
    buffer_add_text(&out, module->prefix);
    buffer_add_byte(&out, '_');
    return buffer_text(&out);
}

bool glue_defined_once(const struct glue_module *module, struct text source)
{
    struct text start = prefix_of(module);
    struct list names = {0};
    for (size_t first = 0, end = 0; first < source.length; first = end + 1) {
        end = first;
        while (end < source.length && source.bytes[end] != '\n') {
            end++;
        }
        struct text line = {source.bytes + first, end - first};
        struct text name = is_top_level(line) ? defined_name(line, start) : (struct text){"", 0};
        if (name.length > 0) {
            list_add_text(module->work.arena, &names, name);
        }
    }
    const struct text *items = names.items;
    size_t repeat = text_first_repeat(module->work.arena, items, names.count);
    if (repeat < names.count) {
        return glue_refuse(module, "generated name", items[repeat], "is defined twice: a slot, a read, a selector member or an entry word spells it");
    }
    return true;
}
