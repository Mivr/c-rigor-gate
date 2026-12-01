#include "options.h"

#include "buffer.h"
#include "native_text.h"
#include "option_integer.h"
#include "pyrepr.h"

#include <stdio.h>
#include <string.h>

enum token_kind { TOKEN_VALUE, TOKEN_OPTION, TOKEN_HELP, TOKEN_UNKNOWN };

struct token {
    enum token_kind kind;
    size_t option;
    char *attached;
};

struct parsing {
    const struct option_parser *parser;
    const struct options_parent *parent;
    struct arguments arguments;
    size_t end;
    struct options *options;
    struct buffer extras;
};

static bool looks_like_number(const char *argument)
{
    const char *digits = argument + 1;
    size_t whole = option_digits_length(digits);
    const char *rest = digits + whole;
    if (*rest == '.') {
        size_t fraction = option_digits_length(rest + 1);
        rest += fraction > 0 ? fraction + 1 : 0;
        whole += fraction;
    }
    return whole > 0 && (*rest == '\0' || strcmp(rest, "\n") == 0);
}

static bool find_option(const struct option_parser *parser, char *argument, struct token *token)
{
    size_t length = strcspn(argument, "=");
    for (size_t i = 0; i < parser->count; i++) {
        if (strlen(parser->specs[i].name) == length && strncmp(parser->specs[i].name, argument, length) == 0) {
            token->kind = TOKEN_OPTION;
            token->option = i;
            token->attached = argument[length] == '=' ? argument + length + 1 : NULL;
            return true;
        }
    }
    return false;
}

static bool find_help(char *argument, struct token *token)
{
    bool is_long = strncmp(argument, "--help", 6) == 0 && (argument[6] == '=' || argument[6] == '\0');
    if (!is_long && argument[1] != 'h') {
        return false;
    }
    char *rest = argument + (is_long ? 6 : 1 + strspn(argument + 1, "h"));
    bool refuses_rest = *rest == '=' || *rest == '-';
    token->kind = TOKEN_HELP;
    token->attached = refuses_rest ? rest + (*rest == '=' ? 1 : 0) : NULL;
    return true;
}

static struct token classify(const struct option_parser *parser, char *argument)
{
    struct token token = {TOKEN_VALUE, 0, NULL};
    if (argument[0] != '-' || argument[1] == '\0') {
        return token;
    }
    if (find_option(parser, argument, &token) || find_help(argument, &token)) {
        return token;
    }
    token.kind = looks_like_number(argument) || strchr(argument, ' ') != NULL ? TOKEN_VALUE : TOKEN_UNKNOWN;
    return token;
}

static enum options_outcome refuse(struct arena *arena, const char *usage, const char *program, struct text message)
{
    struct buffer line;
    buffer_start(&line, arena);
    buffer_add_string(&line, usage);
    buffer_add_string(&line, program);
    buffer_add_string(&line, ": error: ");
    buffer_add_text(&line, message);
    buffer_add_byte(&line, '\n');
    native_text_print_error(arena, buffer_text(&line));
    return OPTIONS_WRONG;
}

static enum options_outcome usage_error(const struct parsing *parsing, struct text message)
{
    return refuse(parsing->options->arena, parsing->parser->usage, parsing->parser->program, message);
}

static enum options_outcome option_error(const struct parsing *parsing, const char *name, const char *why, const char *value)
{
    struct buffer message;
    buffer_start(&message, parsing->options->arena);
    buffer_add_string(&message, "argument ");
    buffer_add_string(&message, name);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, why);
    if (value != NULL) {
        pyrepr_text(&message, native_text_decode(parsing->options->arena, value));
    }
    return usage_error(parsing, buffer_text(&message));
}

static enum options_outcome count_error(const struct parsing *parsing, const struct option_spec *spec)
{
    if (spec->kind != OPTION_GROUP) {
        return option_error(parsing, spec->name, "expected one argument", NULL);
    }
    struct buffer why;
    buffer_start(&why, parsing->options->arena);
    buffer_add_string(&why, "expected ");
    buffer_add_unsigned(&why, spec->count);
    buffer_add_string(&why, " arguments");
    return option_error(parsing, spec->name, buffer_text(&why).bytes, NULL);
}

static bool choice_allows(const struct option_choice *choice, const char *value)
{
    for (size_t i = 0; i < choice->count; i++) {
        if (strcmp(choice->values[i], value) == 0) {
            return true;
        }
    }
    return false;
}

static enum options_outcome choice_error(const struct parsing *parsing, const struct option_choice *choice, const char *value)
{
    struct buffer message;
    buffer_start(&message, parsing->options->arena);
    buffer_add_string(&message, "argument ");
    buffer_add_string(&message, parsing->parser->specs[choice->option].name);
    buffer_add_string(&message, ": invalid choice: ");
    pyrepr_text(&message, native_text_decode(parsing->options->arena, value));
    buffer_add_string(&message, " (choose from ");
    for (size_t i = 0; i < choice->count; i++) {
        buffer_add_string(&message, i > 0 ? ", " : "");
        buffer_add_string(&message, choice->values[i]);
    }
    buffer_add_byte(&message, ')');
    return usage_error(parsing, buffer_text(&message));
}

static enum options_outcome record(struct parsing *parsing, size_t option, char **values)
{
    const struct option_choice *choice = parsing->parent == NULL ? NULL : parsing->parent->choice;
    if (choice != NULL && choice->option == option && !choice_allows(choice, values[0])) {
        return choice_error(parsing, choice, values[0]);
    }
    const struct option_spec *spec = &parsing->parser->specs[option];
    struct option_use *use = &parsing->options->uses[parsing->options->count++];
    use->option = option;
    use->values = values;
    if (spec->kind != OPTION_INTEGER) {
        return OPTIONS_PARSED;
    }
    struct text spelling = native_text_decode(parsing->options->arena, values[0]);
    parsing->options->integer = option_integer(parsing->options->arena, spelling);
    return parsing->options->integer != NULL ? OPTIONS_PARSED : option_error(parsing, spec->name, "invalid int value: ", values[0]);
}

static enum options_outcome take_attached(struct parsing *parsing, struct token token)
{
    const struct option_spec *spec = &parsing->parser->specs[token.option];
    if (spec->kind == OPTION_FLAG) {
        return option_error(parsing, spec->name, "ignored explicit argument ", token.attached);
    }
    if (spec->kind == OPTION_GROUP) {
        return count_error(parsing, spec);
    }
    char **values = arena_allocate(parsing->options->arena, sizeof *values);
    values[0] = token.attached;
    return record(parsing, token.option, values);
}

static bool values_follow(const struct parsing *parsing, const struct option_spec *spec, size_t next)
{
    if (spec->kind == OPTION_GROUP) {
        return parsing->end - next >= spec->count;
    }
    return next < parsing->end && classify(parsing->parser, parsing->arguments.items[next]).kind == TOKEN_VALUE;
}

static size_t width_of(const struct option_spec *spec)
{
    return spec->kind == OPTION_FLAG ? 0 : spec->kind == OPTION_GROUP ? spec->count : 1;
}

static enum options_outcome take_option(struct parsing *parsing, struct token token, size_t *next)
{
    if (token.attached != NULL) {
        return take_attached(parsing, token);
    }
    const struct option_spec *spec = &parsing->parser->specs[token.option];
    if (spec->kind != OPTION_FLAG && !values_follow(parsing, spec, *next)) {
        return count_error(parsing, spec);
    }
    char **values = parsing->arguments.items + *next;
    *next += width_of(spec);
    return record(parsing, token.option, values);
}

static void add_extra(struct parsing *parsing, const char *argument)
{
    buffer_add_byte(&parsing->extras, ' ');
    buffer_add_text(&parsing->extras, native_text_decode(parsing->options->arena, argument));
}

static size_t find_words(const struct option_parser *parser)
{
    size_t option = 0;
    while (option < parser->count && parser->specs[option].kind != OPTION_WORDS) {
        option++;
    }
    return option;
}

static bool is_word(const struct parsing *parsing, size_t next)
{
    return next < parsing->arguments.count && (next >= parsing->end || classify(parsing->parser, parsing->arguments.items[next]).kind == TOKEN_VALUE);
}

static enum options_outcome take_words(struct parsing *parsing, size_t option, size_t *next)
{
    enum options_outcome outcome = OPTIONS_PARSED;
    (*next)--;
    while (outcome == OPTIONS_PARSED && is_word(parsing, *next)) {
        outcome = *next == parsing->end ? OPTIONS_PARSED : record(parsing, option, parsing->arguments.items + *next);
        (*next)++;
    }
    return outcome;
}

static enum options_outcome take_word(struct parsing *parsing, size_t *next)
{
    size_t words = find_words(parsing->parser);
    if (words < parsing->parser->count && !options_has(parsing->options, words)) {
        return take_words(parsing, words, next);
    }
    add_extra(parsing, parsing->arguments.items[*next - 1]);
    return OPTIONS_PARSED;
}

static enum options_outcome take_next(struct parsing *parsing, size_t *next)
{
    char *argument = parsing->arguments.items[*next];
    struct token token = *next < parsing->end ? classify(parsing->parser, argument) : (struct token){TOKEN_VALUE, 0, NULL};
    (*next)++;
    if (token.kind == TOKEN_OPTION) {
        return take_option(parsing, token, next);
    }
    if (token.kind == TOKEN_HELP && token.attached != NULL) {
        return option_error(parsing, "-h/--help", "ignored explicit argument ", token.attached);
    }
    if (token.kind == TOKEN_HELP) {
        fputs(parsing->parser->usage, stdout);
        return OPTIONS_HELP;
    }
    if (token.kind == TOKEN_VALUE) {
        return take_word(parsing, next);
    }
    add_extra(parsing, argument);
    return OPTIONS_PARSED;
}

static enum options_outcome check_extras(const struct parsing *parsing)
{
    if (parsing->extras.length == 0) {
        return OPTIONS_PARSED;
    }
    struct buffer message;
    buffer_start(&message, parsing->options->arena);
    buffer_add_string(&message, "unrecognized arguments:");
    buffer_add_text(&message, buffer_text(&parsing->extras));
    if (parsing->parent == NULL) {
        return usage_error(parsing, buffer_text(&message));
    }
    return refuse(parsing->options->arena, parsing->parent->usage, parsing->parent->program, buffer_text(&message));
}

static enum options_outcome check_complete(struct parsing *parsing)
{
    struct buffer message;
    buffer_start(&message, parsing->options->arena);
    for (size_t i = 0; i < parsing->parser->count; i++) {
        if (parsing->parser->specs[i].required && !options_has(parsing->options, i)) {
            buffer_add_string(&message, message.length == 0 ? "the following arguments are required: " : ", ");
            buffer_add_string(&message, parsing->parser->specs[i].name);
        }
    }
    return message.length == 0 ? check_extras(parsing) : usage_error(parsing, buffer_text(&message));
}

enum options_outcome options_parse(const struct option_parser *parser, struct arguments arguments, struct options *options)
{
    return options_parse_below(NULL, parser, arguments, options);
}

enum options_outcome options_parse_below(const struct options_parent *parent, const struct option_parser *parser,
                                         struct arguments arguments, struct options *options)
{
    struct parsing parsing = {.parser = parser, .parent = parent, .arguments = arguments, .options = options};
    options->uses = arena_allocate(options->arena, (arguments.count + 1) * sizeof *options->uses);
    options->count = 0;
    options->integer = NULL;
    buffer_start(&parsing.extras, options->arena);
    while (parsing.end < arguments.count && strcmp(arguments.items[parsing.end], "--") != 0) {
        parsing.end++;
    }
    enum options_outcome outcome = OPTIONS_PARSED;
    for (size_t next = 0; next < arguments.count && outcome == OPTIONS_PARSED;) {
        outcome = take_next(&parsing, &next);
    }
    return outcome == OPTIONS_PARSED ? check_complete(&parsing) : outcome;
}

char *const *options_last_values(const struct options *options, size_t option)
{
    for (size_t i = options->count; i > 0; i--) {
        if (options->uses[i - 1].option == option) {
            return options->uses[i - 1].values;
        }
    }
    return NULL;
}

const char *options_last(const struct options *options, size_t option)
{
    char *const *values = options_last_values(options, option);
    return values == NULL ? NULL : values[0];
}

size_t options_uses(const struct options *options, size_t option)
{
    size_t count = 0;
    for (size_t i = 0; i < options->count; i++) {
        count += options->uses[i].option == option ? 1 : 0;
    }
    return count;
}

bool options_has(const struct options *options, size_t option)
{
    return options_uses(options, option) > 0;
}
