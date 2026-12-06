#include "glue_words.h"

#include "c_names.h"
#include "report.h"

enum { COUNT_DIGITS = 6, DECIMAL = 10 };

bool glue_refuse(const struct glue_module *module, const char *what, struct text name, const char *why)
{
    struct buffer message;
    buffer_start(&message, module->work.arena);
    buffer_add_string(&message, what);
    buffer_add_string(&message, " '");
    buffer_add_text(&message, name);
    buffer_add_string(&message, "' ");
    buffer_add_string(&message, why);
    return report_refuse(module->work.failure, &message);
}

bool glue_split(const struct glue_module *module, struct text spec, struct list *words)
{
    size_t start = 0;
    for (size_t i = 0; i <= spec.length; i++) {
        if (i < spec.length && spec.bytes[i] != ' ') {
            continue;
        }
        if (i == start) {
            return glue_refuse(module, "wiring", spec, "has an empty word: words are separated by one blank");
        }
        list_add_text(module->work.arena, words, (struct text){spec.bytes + start, i - start});
        start = i + 1;
    }
    return true;
}

static bool is_lower(char byte)
{
    return byte >= 'a' && byte <= 'z';
}

bool glue_is_word(struct text name)
{
    if (name.length == 0 || !is_lower(name.bytes[0])) {
        return false;
    }
    for (size_t i = 1; i < name.length; i++) {
        char byte = name.bytes[i];
        if (!is_lower(byte) && !c_name_is_digit(byte) && byte != '_') {
            return false;
        }
    }
    return true;
}

bool glue_is_dotted(struct text name)
{
    size_t start = 0;
    size_t parts = 0;
    for (size_t i = 0; i <= name.length; i++) {
        if (i < name.length && name.bytes[i] != '.') {
            continue;
        }
        if (!glue_is_word((struct text){name.bytes + start, i - start})) {
            return false;
        }
        parts++;
        start = i + 1;
    }
    return parts >= 2;
}

static struct text first_word(struct text name)
{
    size_t length = 0;
    while (length < name.length && name.bytes[length] != '.') {
        length++;
    }
    return (struct text){name.bytes, length};
}

static struct text underscored(struct arena *arena, struct text name)
{
    char *bytes = arena_copy(arena, name.bytes, name.length);
    for (size_t i = 0; i < name.length; i++) {
        bytes[i] = bytes[i] == '.' ? '_' : bytes[i];
    }
    return (struct text){bytes, name.length};
}

struct text glue_entry_word(const struct glue_module *module, const struct glue_entry *entry)
{
    struct text head = first_word(entry->name);
    bool own = text_equal(head, first_word(module->name)) || text_is(head, "rt");
    struct text rest = {entry->name.bytes + head.length + 1, entry->name.length - head.length - 1};
    return underscored(module->work.arena, own ? rest : entry->name);
}

struct text glue_use_word(const struct glue_module *module, const struct glue_use *use)
{
    if (use->entry == NULL) {
        return use->slot->name;
    }
    return glue_entry_word(module, use->entry);
}

void glue_add_upper(struct buffer *out, struct text name)
{
    for (size_t i = 0; i < name.length; i++) {
        char byte = name.bytes[i];
        buffer_add_byte(out, is_lower(byte) ? (char)(byte - 'a' + 'A') : byte);
    }
}

bool glue_parse_count(struct text digits, long long *count)
{
    if (digits.length == 0 || digits.length > COUNT_DIGITS || digits.bytes[0] == '0') {
        return false;
    }
    long long value = 0;
    for (size_t i = 0; i < digits.length; i++) {
        if (!c_name_is_digit(digits.bytes[i])) {
            return false;
        }
        value = value * DECIMAL + (digits.bytes[i] - '0');
    }
    *count = value;
    return true;
}
