#include "arguments.h"

#include "pytext.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

struct argument_walk {
    struct work work;
    struct argument_parser *parser;
    int count;
    char **arguments;
    int index;
    bool only_positionals;
    struct list unrecognized;
};

int find_separator(int argument_count, char **arguments)
{
    for (int i = 0; i < argument_count; i++) {
        if (strcmp(arguments[i], "--") == 0) {
            return i;
        }
    }
    return argument_count;
}

static struct option *find_option(const struct argument_parser *parser, struct text name)
{
    for (size_t i = 0; i < parser->option_count; i++) {
        if (text_is(name, parser->options[i].name)) {
            return &parser->options[i];
        }
    }
    return NULL;
}

static size_t digit_length(struct text value, size_t offset)
{
    size_t length = 1;
    bool digit = offset < value.length && unicode_decimal_digit(utf8_decode(value, offset, &length)) >= 0;
    return digit ? length : 0;
}

static size_t digits_end(struct text value, size_t offset)
{
    size_t length = digit_length(value, offset);
    while (length > 0) {
        offset += length;
        length = digit_length(value, offset);
    }
    return offset;
}

static bool is_negative_number(struct text argument)
{
    size_t end = argument.length - (argument.bytes[argument.length - 1] == '\n' ? 1 : 0);
    struct text number = text_slice(argument, 0, end);
    size_t whole = digits_end(number, 1);
    bool pointed = whole < end && number.bytes[whole] == '.';
    return pointed ? whole + 1 < end && digits_end(number, whole + 1) == end : whole > 1 && whole == end;
}

static bool is_help(struct text argument)
{
    return argument.bytes[1] == 'h' || text_is(argument, "--help") || text_starts_with(argument, text_of("--help="));
}

static bool is_positional(const struct argument_walk *walk, int index)
{
    struct text argument = text_of(walk->arguments[index]);
    if (walk->only_positionals || argument.length < 2 || argument.bytes[0] != '-') {
        return true;
    }
    struct text name = text_slice(argument, 0, text_find(argument, text_of("="), 0));
    if (text_is(argument, "--") || is_help(argument) || find_option(walk->parser, name) != NULL) {
        return false;
    }
    return is_negative_number(argument) || text_contains(argument, " ");
}

static bool fail_usage(struct work work, const char *program, struct text problem)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, program);
    buffer_add_string(&message, ": error: ");
    buffer_add_text(&message, problem);
    return work_fail(work, "UsageError", &message);
}

static bool fail_count(const struct argument_walk *walk, const struct option *option)
{
    struct buffer problem;
    buffer_start(&problem, walk->work.arena);
    buffer_add_string(&problem, "argument ");
    buffer_add_string(&problem, option->name);
    buffer_add_string(&problem, ": expected ");
    if (option->value_count == 1) {
        buffer_add_string(&problem, "one argument");
    } else {
        buffer_add_unsigned(&problem, option->value_count);
        buffer_add_string(&problem, " arguments");
    }
    return fail_usage(walk->work, walk->parser->program, buffer_text(&problem));
}

static bool is_value(const struct argument_walk *walk, const struct option *option)
{
    bool grouped = option->value_count > 1;
    return walk->index < walk->count &&
           (grouped ? strcmp(walk->arguments[walk->index], "--") != 0 : is_positional(walk, walk->index));
}

static bool read_values(struct argument_walk *walk, struct option *option)
{
    for (size_t i = 0; i < option->value_count; i++) {
        if (!is_value(walk, option)) {
            return fail_count(walk, option);
        }
        list_add_text(walk->work.arena, &option->values, text_of(walk->arguments[walk->index++]));
    }
    return true;
}

static bool read_option(struct argument_walk *walk)
{
    struct text argument = text_of(walk->arguments[walk->index++]);
    struct option *option = find_option(walk->parser, argument);
    if (option != NULL) {
        return read_values(walk, option);
    }
    size_t equals = text_find(argument, text_of("="), 0);
    option = find_option(walk->parser, text_slice(argument, 0, equals));
    if (option == NULL) {
        list_add_text(walk->work.arena, &walk->unrecognized, argument);
        return true;
    }
    if (option->value_count != 1) {
        return fail_count(walk, option);
    }
    list_add_text(walk->work.arena, &option->values, text_from(argument, equals + 1));
    return true;
}

static void read_positionals(struct argument_walk *walk)
{
    bool wanted = walk->parser->positional_name != NULL && walk->parser->positionals.count == 0;
    struct list *found = wanted ? &walk->parser->positionals : &walk->unrecognized;
    while (walk->index < walk->count && is_positional(walk, walk->index)) {
        list_add_text(walk->work.arena, found, text_of(walk->arguments[walk->index++]));
    }
}

static struct text joined(struct arena *arena, const struct list *texts, const char *separator)
{
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < texts->count; i++) {
        buffer_add_string(&out, i == 0 ? "" : separator);
        buffer_add_text(&out, list_text(texts, i));
    }
    return buffer_text(&out);
}

static struct list missing_names(const struct argument_walk *walk)
{
    const struct argument_parser *parser = walk->parser;
    struct list missing = {NULL, 0, 0};
    for (size_t i = 0; i < parser->option_count; i++) {
        if (parser->options[i].required && parser->options[i].values.count == 0) {
            list_add_text(walk->work.arena, &missing, text_of(parser->options[i].name));
        }
    }
    if (parser->positional_name != NULL && parser->positionals.count == 0) {
        list_add_text(walk->work.arena, &missing, text_of(parser->positional_name));
    }
    return missing;
}

static bool check_complete(const struct argument_walk *walk)
{
    const struct argument_parser *parser = walk->parser;
    struct list missing = missing_names(walk);
    const struct list *problems = missing.count > 0 ? &missing : &walk->unrecognized;
    const char *reason = missing.count > 0 ? "the following arguments are required: " : "unrecognized arguments: ";
    if (problems->count == 0) {
        return true;
    }
    struct text names = joined(walk->work.arena, problems, missing.count > 0 ? ", " : " ");
    bool outer = missing.count == 0 && parser->outer_program != NULL;
    return fail_usage(walk->work, outer ? parser->outer_program : parser->program, text_concat(walk->work.arena, text_of(reason), names));
}

bool arguments_parse(struct work work, struct argument_parser *parser, int argument_count, char **arguments)
{
    struct argument_walk walk = {.work = work, .parser = parser, .count = argument_count, .arguments = arguments};
    while (walk.index < walk.count) {
        if (is_positional(&walk, walk.index)) {
            read_positionals(&walk);
        } else if (strcmp(walk.arguments[walk.index], "--") == 0) {
            walk.only_positionals = true;
            list_add_text(work.arena, &walk.unrecognized, text_of(walk.arguments[walk.index++]));
        } else if (!read_option(&walk)) {
            return false;
        }
    }
    return check_complete(&walk);
}

int arguments_first_word(int argument_count, char **arguments)
{
    struct argument_parser parser = {.program = ""};
    struct argument_walk walk = {.parser = &parser, .count = argument_count, .arguments = arguments};
    while (walk.index < walk.count && !is_positional(&walk, walk.index)) {
        walk.index++;
    }
    return walk.index;
}

const char *option_string(const struct option *option)
{
    return option->values.count == 0 ? NULL : list_text(&option->values, option->values.count - 1).bytes;
}
