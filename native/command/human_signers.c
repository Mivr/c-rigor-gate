#include "human_signers.h"

#include "buffer.h"
#include "native_text.h"
#include "pytext.h"
#include "text_set.h"
#include "utf8.h"

enum { NAME_FIELD, OPTIONS_FIELD, TYPE_FIELD, KEY_FIELD, FIELD_COUNT };

static const char human_options[] = "namespaces=\"c-rigor-gate-human\"";

static bool read_text(struct signing signing, const char *path, struct text *contents)
{
    return file_read(signing.arena, path, contents, signing.failure) &&
           utf8_require_valid(signing.arena, *contents, signing.failure);
}

static bool cannot_read(struct signing signing, const char *path, const struct failure *problem)
{
    struct buffer message;
    buffer_start(&message, signing.arena);
    buffer_add_string(&message, "cannot read human signers ");
    buffer_add_text(&message, native_text_decode(signing.arena, path));
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, problem->message);
    return failure_raise(signing.failure, "InternalError", buffer_text(&message));
}

static void start_line_message(struct signing signing, struct buffer *message, size_t number)
{
    buffer_start(message, signing.arena);
    buffer_add_string(message, "human signers line ");
    buffer_add_unsigned(message, number);
}

static bool refuse_form(struct signing signing, size_t number)
{
    struct buffer message;
    start_line_message(signing, &message, number);
    buffer_add_string(&message, ": needs <principal> ");
    buffer_add_string(&message, human_options);
    buffer_add_string(&message, " <key type> <key>");
    return failure_raise(signing.failure, "InternalError", buffer_text(&message));
}

static bool refuse_shared_key(struct signing signing, size_t number, struct text name)
{
    struct buffer message;
    start_line_message(signing, &message, number);
    buffer_add_string(&message, ": the key of ");
    buffer_add_text(&message, name);
    buffer_add_string(&message, " is also in allowed_signers");
    return failure_raise(signing.failure, "InternalError", buffer_text(&message));
}

static bool check_line(struct signing signing, struct text line, size_t number, const struct text_set *agent_words)
{
    struct list fields = pytext_split_words(signing.arena, line);
    if (fields.count == 0 || text_starts_with(list_text(&fields, NAME_FIELD), text_of("#"))) {
        return true;
    }
    if (fields.count < FIELD_COUNT || !text_is(list_text(&fields, OPTIONS_FIELD), human_options)) {
        return refuse_form(signing, number);
    }
    return !text_set_has(agent_words, list_text(&fields, KEY_FIELD)) || refuse_shared_key(signing, number, list_text(&fields, NAME_FIELD));
}

bool human_signers_check(struct signing signing, const char *path, const char *allowed_signers)
{
    struct failure problem;
    failure_clear(&problem);
    struct signing reading = {signing.arena, &problem};
    struct text humans;
    struct text agents;
    if (!read_text(reading, path, &humans) || !read_text(reading, allowed_signers, &agents)) {
        return cannot_read(signing, path, &problem);
    }
    struct text_set agent_words;
    struct list words = pytext_split_words(signing.arena, agents);
    text_set_build(signing.arena, words.items, words.count, &agent_words);
    struct list lines = pytext_splitlines(signing.arena, humans);
    for (size_t i = 0; i < lines.count; i++) {
        if (!check_line(signing, list_text(&lines, i), i + 1, &agent_words)) {
            return false;
        }
    }
    return true;
}
