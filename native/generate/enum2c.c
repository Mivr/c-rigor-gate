#include "enum2c.h"

#include "c_names.h"
#include "enum_values.h"
#include "native_text.h"
#include "output_file.h"
#include "pyrepr.h"
#include "report.h"
#include "sha256.h"

#include <string.h>

enum { MAX_SYMBOL = 24, GUARD_DIGITS = 16 };

enum option_index { OPTION_SYMBOL, OPTION_HEADER, OPTION_ENUM_VALUE, OPTION_OUT_H, OPTION_OUT_C };

static const struct option_spec option_specs[] = {
    {"--symbol", OPTION_VALUE, 1, true}, {"--header", OPTION_VALUE, 1, true}, {"--value", OPTION_VALUE, 1, false},
    {"--out-h", OPTION_VALUE, 1, true},  {"--out-c", OPTION_VALUE, 1, true},
};

static const struct option_parser parser = {
    "enum2c",
    "usage: enum2c [-h] --symbol SYMBOL --header HEADER [--value VALUE] --out-h\n"
    "              OUT_H --out-c OUT_C\n",
    option_specs, sizeof option_specs / sizeof option_specs[0]};

struct enumeration {
    struct arena *arena;
    struct failure *failure;
    struct text symbol;
    struct text header;
    struct enum_values values;
};

static bool refuse_symbol(const struct enumeration *enumeration, const char *why)
{
    struct buffer message;
    buffer_start(&message, enumeration->arena);
    buffer_add_string(&message, "symbol ");
    pyrepr_text(&message, enumeration->symbol);
    buffer_add_string(&message, why);
    return report_refuse(enumeration->failure, &message);
}

static bool refuse_future_name(const struct enumeration *enumeration)
{
    struct buffer why;
    buffer_start(&why, enumeration->arena);
    buffer_add_string(&why, ": the decoder ");
    buffer_add_text(&why, enumeration->symbol);
    buffer_add_string(&why, "_decode is a reserved name (C17 7.31)");
    return refuse_symbol(enumeration, buffer_text(&why).bytes);
}

static bool is_future_name(const char *symbol)
{
    static const char *const prefixes[] = {"str", "mem", "is", "to"};
    for (size_t i = 0; i < sizeof prefixes / sizeof prefixes[0]; i++) {
        size_t length = strlen(prefixes[i]);
        if (strncmp(symbol, prefixes[i], length) == 0 && symbol[length] >= 'a' && symbol[length] <= 'z') {
            return true;
        }
    }
    return symbol[0] == 'E' && ((symbol[1] >= '0' && symbol[1] <= '9') || (symbol[1] >= 'A' && symbol[1] <= 'Z'));
}

static bool check_symbol(const struct enumeration *enumeration)
{
    if (!c_name_is_identifier(enumeration->symbol)) {
        return refuse_symbol(enumeration, " is not a C identifier ([A-Za-z][A-Za-z0-9_]*)");
    }
    if (enumeration->symbol.length > MAX_SYMBOL) {
        return refuse_symbol(enumeration, " is longer than 24 characters");
    }
    if (enum_name_is_taken(enumeration->symbol)) {
        return refuse_symbol(enumeration, " is a C keyword or a name the decoder uses");
    }
    return !is_future_name(enumeration->symbol.bytes) || refuse_future_name(enumeration);
}

static bool check_header(const struct enumeration *enumeration)
{
    if (c_name_is_plain_include(enumeration->header) && enumeration->header.bytes[0] != '/') {
        return true;
    }
    struct buffer message;
    buffer_start(&message, enumeration->arena);
    pyrepr_text(&message, enumeration->header);
    buffer_add_string(&message, " is not a plain include path");
    return report_refuse(enumeration->failure, &message);
}

static bool check_own_names(const struct enumeration *enumeration)
{
    struct buffer decoder;
    buffer_start(&decoder, enumeration->arena);
    buffer_add_text(&decoder, enumeration->symbol);
    buffer_add_string(&decoder, "_decode");
    for (size_t i = 0; i < enumeration->values.count; i++) {
        struct text name = enumeration->values.items[i].name;
        if (text_equal(name, enumeration->symbol) || text_equal(name, buffer_text(&decoder))) {
            struct buffer message;
            buffer_start(&message, enumeration->arena);
            buffer_add_string(&message, "name ");
            buffer_add_text(&message, name);
            buffer_add_string(&message, " is the enum's own symbol or its decoder");
            return report_refuse(enumeration->failure, &message);
        }
    }
    return true;
}

static struct text guard(const struct enumeration *enumeration)
{
    struct buffer digest;
    buffer_start(&digest, enumeration->arena);
    sha256_hex(&digest, enumeration->header);
    struct buffer out;
    buffer_start(&out, enumeration->arena);
    buffer_add_string(&out, "C_ENUM_");
    c_name_add_upper(&out, enumeration->symbol);
    buffer_add_byte(&out, '_');
    c_name_add_upper(&out, (struct text){digest.bytes, GUARD_DIGITS});
    buffer_add_string(&out, "_H\n");
    return buffer_text(&out);
}

static void add_signature(struct buffer *out, struct text symbol)
{
    buffer_add_string(out, "bool ");
    buffer_add_text(out, symbol);
    buffer_add_string(out, "_decode(uint32_t raw, enum ");
    buffer_add_text(out, symbol);
    buffer_add_string(out, " *out)");
}

static void add_enumerators(struct buffer *out, const struct enum_values *values)
{
    for (size_t i = 0; i < values->count; i++) {
        buffer_add_string(out, "    ");
        buffer_add_text(out, values->items[i].name);
        buffer_add_string(out, " = ");
        buffer_add_text(out, values->items[i].number);
        buffer_add_string(out, ",\n");
    }
}

static struct text render_header(const struct enumeration *enumeration)
{
    struct text guard_name = guard(enumeration);
    struct buffer out;
    buffer_start(&out, enumeration->arena);
    buffer_add_string(&out, "/* Generated by enum2c.py (c_enum). Do not edit. */\n#ifndef ");
    buffer_add_text(&out, guard_name);
    buffer_add_string(&out, "#define ");
    buffer_add_text(&out, guard_name);
    buffer_add_string(&out, "\n#include <stdbool.h>\n#include <stdint.h>\n\nenum ");
    buffer_add_text(&out, enumeration->symbol);
    buffer_add_string(&out, " {\n");
    add_enumerators(&out, &enumeration->values);
    buffer_add_string(&out, "};\n\n/* true: `raw` is the value of an enumerator, now in *out; false: it is none, *out is unchanged. */\n");
    add_signature(&out, enumeration->symbol);
    buffer_add_string(&out, ";\n\n#endif\n");
    return buffer_text(&out);
}

static struct text render_source(const struct enumeration *enumeration)
{
    struct buffer out;
    buffer_start(&out, enumeration->arena);
    buffer_add_string(&out, "/* Generated by enum2c.py (c_enum). Do not edit. */\n#include \"");
    buffer_add_text(&out, enumeration->header);
    buffer_add_string(&out, "\"\n\n#include <stdbool.h>\n#include <stdint.h>\n\n");
    add_signature(&out, enumeration->symbol);
    buffer_add_string(&out, " {\n    switch (raw) {\n");
    for (size_t i = 0; i < enumeration->values.count; i++) {
        buffer_add_string(&out, "    case ");
        buffer_add_text(&out, enumeration->values.items[i].number);
        buffer_add_string(&out, "U:\n        *out = ");
        buffer_add_text(&out, enumeration->values.items[i].name);
        buffer_add_string(&out, ";\n        return true;\n");
    }
    buffer_add_string(&out, "    default:\n        return false;\n    }\n}\n");
    return buffer_text(&out);
}

static struct json_value *value_items(struct arena *arena, const struct options *options)
{
    struct json_value *items = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < options->count; i++) {
        if (options->uses[i].option == OPTION_ENUM_VALUE) {
            json_append(arena, items, json_string(arena, native_text_decode(arena, options->uses[i].values[0])));
        }
    }
    return items;
}

static void generate(struct enumeration *enumeration, const struct options *options)
{
    struct arena *arena = enumeration->arena;
    if (!check_symbol(enumeration) || !check_header(enumeration)) {
        return;
    }
    if (!enum_values_parse(arena, value_items(arena, options), &enumeration->values, enumeration->failure) || !check_own_names(enumeration)) {
        return;
    }
    if (output_file_write(arena, options_last(options, OPTION_OUT_H), render_header(enumeration), enumeration->failure)) {
        output_file_write(arena, options_last(options, OPTION_OUT_C), render_source(enumeration), enumeration->failure);
    }
}

int enum2c_run(struct arena *arena, struct arguments arguments)
{
    struct options options = {.arena = arena};
    enum options_outcome outcome = options_parse(&parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
    }
    struct failure failure;
    failure_clear(&failure);
    struct enumeration enumeration = {.arena = arena, .failure = &failure};
    enumeration.symbol = native_text_decode(arena, options_last(&options, OPTION_SYMBOL));
    enumeration.header = native_text_decode(arena, options_last(&options, OPTION_HEADER));
    generate(&enumeration, &options);
    return report_failure(arena, parser.program, &failure);
}
