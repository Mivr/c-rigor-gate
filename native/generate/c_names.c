#include "c_names.h"

#include <string.h>

static bool is_letter(char byte)
{
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
}

bool c_name_is_digit(char byte)
{
    return byte >= '0' && byte <= '9';
}

bool c_name_is_alphanumeric(char byte)
{
    return is_letter(byte) || c_name_is_digit(byte);
}

bool c_name_is_identifier(struct text name)
{
    if (name.length == 0 || !is_letter(name.bytes[0])) {
        return false;
    }
    for (size_t i = 1; i < name.length; i++) {
        if (!c_name_is_alphanumeric(name.bytes[i]) && name.bytes[i] != '_') {
            return false;
        }
    }
    return true;
}

bool c_name_is_keyword(struct text name)
{
    static const char *const keywords[] = {
        "auto",     "break",  "case",    "char",     "const",    "continue", "default",  "do",     "double", "else",
        "enum",     "extern", "float",   "for",      "goto",     "if",       "inline",   "int",    "long",   "register",
        "restrict", "return", "short",   "signed",   "sizeof",   "static",   "struct",   "switch", "typedef", "union",
        "unsigned", "void",   "volatile", "while",   "bool",     "true",     "false",    "NULL",
    };
    for (size_t i = 0; i < sizeof keywords / sizeof keywords[0]; i++) {
        if (text_is(name, keywords[i])) {
            return true;
        }
    }
    return false;
}

static bool is_parent_segment(struct text path, size_t start)
{
    bool opens = start == 0 || path.bytes[start - 1] == '/';
    bool dots = start + 1 < path.length && path.bytes[start] == '.' && path.bytes[start + 1] == '.';
    return opens && dots && (start + 2 == path.length || path.bytes[start + 2] == '/');
}

bool c_name_is_plain_include(struct text path)
{
    for (size_t i = 0; i < path.length; i++) {
        char byte = path.bytes[i];
        bool allowed = c_name_is_alphanumeric(byte) || (byte != '\0' && strchr("_./+-", byte) != NULL);
        if (!allowed || is_parent_segment(path, i)) {
            return false;
        }
    }
    return path.length > 0;
}

void c_name_add_upper(struct buffer *out, struct text name)
{
    for (size_t i = 0; i < name.length; i++) {
        char byte = name.bytes[i];
        buffer_add_byte(out, byte >= 'a' && byte <= 'z' ? (char)(byte - 'a' + 'A') : byte);
    }
}
