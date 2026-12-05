#include "sim.h"

#include "buffer.h"

static void add_words(struct buffer *out, struct sim_words words)
{
    buffer_add_string(out, words.before);
    buffer_add_text(out, words.name);
    buffer_add_string(out, words.after);
}

bool sim_fail(struct judge_context *context, struct sim_words where, struct sim_words why)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "sim: ");
    add_words(&message, where);
    buffer_add_string(&message, ": ");
    add_words(&message, why);
    return judge_internal_error(context, buffer_text(&message));
}

struct sim_words sim_word(const char *word)
{
    return (struct sim_words){word, text_of(""), ""};
}

struct sim_words sim_name(struct text name)
{
    return (struct sim_words){"", name, ""};
}

bool sim_only_keys(struct judge_context *context, struct sim_words where, const struct json_value *table, struct name_list names)
{
    if (pycheck_only_keys(table, names)) {
        return true;
    }
    struct buffer allowed;
    buffer_start(&allowed, context->arena);
    pycheck_sorted_names(&allowed, names);
    return sim_fail(context, where, (struct sim_words){"may only contain ", buffer_text(&allowed), ""});
}

bool sim_integer(struct judge_context *context, struct sim_words where, const struct json_value *value, long long low)
{
    static const long long high = 1LL << 40;
    if (value->kind == JSON_INTEGER && value->digits.length == 0 && value->integer >= low && value->integer <= high) {
        return true;
    }
    return sim_fail(context, where, sim_word(low == 0 ? "must be an integer in [0, 1099511627776]" : "must be an integer in [1, 1099511627776]"));
}

bool sim_natural(struct judge_context *context, struct sim_words where, const struct json_value *value)
{
    return json_is_natural(value) || sim_fail(context, where, sim_word("must be a non-negative integer"));
}

bool sim_hex_digits(struct text value, size_t length)
{
    bool valid = value.length == length;
    for (size_t i = 0; valid && i < length; i++) {
        char digit = value.bytes[i];
        valid = (digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f');
    }
    return valid;
}

bool sim_is_hex(const struct json_value *value, size_t length)
{
    return value->kind == JSON_STRING && sim_hex_digits(value->string, length);
}
