#include "enum_values.h"

#include "c_names.h"
#include "json_read_number.h"
#include "pyrepr.h"
#include "report.h"

#include <string.h>

enum { MAX_VALUE = 2147483647, MAX_VALUES = 4096 };

struct value_parser {
    struct arena *arena;
    struct failure *failure;
    struct json_value *names;
    struct json_value *numbers;
};

bool enum_name_is_taken(struct text name)
{
    return c_name_is_keyword(name) || text_is(name, "raw") || text_is(name, "out");
}

static bool is_decimal(struct text digits)
{
    for (size_t i = 0; i < digits.length; i++) {
        if (digits.bytes[i] < '0' || digits.bytes[i] > '9') {
            return false;
        }
    }
    return digits.length == 1 || (digits.length > 1 && digits.bytes[0] != '0');
}

static bool refuse_item(const struct value_parser *parser, struct text item)
{
    struct buffer message;
    buffer_start(&message, parser->arena);
    pyrepr_text(&message, item);
    buffer_add_string(&message, " is not NAME=VALUE with NAME a C identifier");
    return report_refuse(parser->failure, &message);
}

static bool refuse_taken_name(const struct value_parser *parser, struct text name)
{
    struct buffer message;
    buffer_start(&message, parser->arena);
    buffer_add_string(&message, "name ");
    pyrepr_text(&message, name);
    buffer_add_string(&message, " is a C keyword or a name the decoder uses");
    return report_refuse(parser->failure, &message);
}

static bool refuse_number(const struct value_parser *parser, const struct enum_value *value)
{
    struct buffer message;
    buffer_start(&message, parser->arena);
    buffer_add_text(&message, value->name);
    buffer_add_string(&message, ": value ");
    pyrepr_text(&message, value->number);
    buffer_add_string(&message, " is not a decimal integer from 0 to 2147483647");
    return report_refuse(parser->failure, &message);
}

static bool refuse_repeated_name(const struct value_parser *parser, struct text name)
{
    struct buffer message;
    buffer_start(&message, parser->arena);
    buffer_add_string(&message, "name ");
    buffer_add_text(&message, name);
    buffer_add_string(&message, " is given twice");
    return report_refuse(parser->failure, &message);
}

static bool refuse_repeated_number(const struct value_parser *parser, const struct enum_value *value, struct text owner)
{
    struct buffer message;
    buffer_start(&message, parser->arena);
    buffer_add_string(&message, "value ");
    buffer_add_text(&message, value->number);
    buffer_add_string(&message, " is given twice (");
    buffer_add_text(&message, owner);
    buffer_add_string(&message, " and ");
    buffer_add_text(&message, value->name);
    buffer_add_byte(&message, ')');
    return report_refuse(parser->failure, &message);
}

static bool check_number(const struct value_parser *parser, const struct enum_value *value)
{
    if (!is_decimal(value->number)) {
        return refuse_number(parser, value);
    }
    if (!json_integer_digits_fit(parser->arena, value->number, parser->failure)) {
        return false;
    }
    const struct json_value *number = json_integer_from_digits(parser->arena, value->number);
    return (number->digits.length == 0 && number->integer <= MAX_VALUE) || refuse_number(parser, value);
}

static bool split_item(const struct value_parser *parser, struct text item, struct enum_value *value)
{
    const char *separator = item.length > 0 ? memchr(item.bytes, '=', item.length) : NULL;
    size_t length = separator != NULL ? (size_t)(separator - item.bytes) : item.length;
    value->name = (struct text){item.bytes, length};
    if (separator == NULL || !c_name_is_identifier(value->name)) {
        return refuse_item(parser, item);
    }
    value->number = (struct text){separator + 1, item.length - length - 1};
    return true;
}

static bool parse_item(const struct value_parser *parser, struct text item, struct enum_value *value)
{
    if (!split_item(parser, item, value)) {
        return false;
    }
    if (enum_name_is_taken(value->name)) {
        return refuse_taken_name(parser, value->name);
    }
    if (!check_number(parser, value)) {
        return false;
    }
    if (json_get(parser->names, value->name) != NULL) {
        return refuse_repeated_name(parser, value->name);
    }
    const struct json_value *owner = json_get(parser->numbers, value->number);
    if (owner != NULL) {
        return refuse_repeated_number(parser, value, owner->string);
    }
    struct json_value *name = json_string(parser->arena, value->name);
    json_put(parser->arena, parser->names, value->name, name);
    json_put(parser->arena, parser->numbers, value->number, name);
    return true;
}

static bool check_count(struct arena *arena, size_t count, struct failure *failure)
{
    if (count > 0 && count <= MAX_VALUES) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, arena);
    if (count == 0) {
        buffer_add_string(&message, "an enum needs at least one value");
        return report_refuse(failure, &message);
    }
    buffer_add_unsigned(&message, count);
    buffer_add_string(&message, " values is more than 4096");
    return report_refuse(failure, &message);
}

bool enum_values_parse(struct arena *arena, const struct json_value *items, struct enum_values *values, struct failure *failure)
{
    if (!check_count(arena, items->count, failure)) {
        return false;
    }
    struct value_parser parser = {arena, failure, json_new(arena, JSON_OBJECT), json_new(arena, JSON_OBJECT)};
    values->items = arena_allocate(arena, items->count * sizeof *values->items);
    values->count = items->count;
    for (size_t i = 0; i < items->count; i++) {
        if (!parse_item(&parser, items->items[i]->string, &values->items[i])) {
            return false;
        }
    }
    return true;
}
