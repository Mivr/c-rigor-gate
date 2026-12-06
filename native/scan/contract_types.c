#include "contract_types.h"

struct type_cursor {
    struct text type;
    size_t offset;
};

static const char *const free_types[] = {"ev_head", "ev_bytes"};
static const char *const handle_types[] = {"ev_view", "ev_out", "ev_view_read"};

static bool is_word_byte(char byte)
{
    return byte == '_' || (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9');
}

static bool is_blank(char byte)
{
    return byte == ' ' || byte == '\n' || byte == '\t' || byte == '\r';
}

static struct text next_token(struct type_cursor *cursor)
{
    struct text type = cursor->type;
    while (cursor->offset < type.length && is_blank(type.bytes[cursor->offset])) {
        cursor->offset++;
    }
    size_t start = cursor->offset;
    if (start >= type.length) {
        return (struct text){type.bytes + start, 0};
    }
    size_t end = start + 1;
    while (is_word_byte(type.bytes[start]) && end < type.length && is_word_byte(type.bytes[end])) {
        end++;
    }
    cursor->offset = end;
    return (struct text){type.bytes + start, end - start};
}

static bool is_qualifier(struct text token)
{
    return text_is(token, "const") || text_is(token, "volatile") || text_is(token, "restrict") || text_is(token, "_Atomic");
}

static bool is_tag_keyword(struct text token)
{
    return text_is(token, "struct") || text_is(token, "union") || text_is(token, "enum");
}

static struct text next_meaningful(struct type_cursor *cursor)
{
    struct text token = next_token(cursor);
    while (is_qualifier(token)) {
        token = next_token(cursor);
    }
    return token;
}

static bool in_list(struct text word, const char *const *list, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (text_is(word, list[i])) {
            return true;
        }
    }
    return false;
}

static bool is_contract_name(const struct contract_names *names, struct text word, bool tagged)
{
    return text_set_has(tagged ? &names->tags : &names->typedefs, word);
}

static enum contract_type_use use_of(struct text word, struct type_cursor after)
{
    if (in_list(word, free_types, sizeof free_types / sizeof free_types[0])) {
        return CONTRACT_TYPE_FINE;
    }
    if (!in_list(word, handle_types, sizeof handle_types / sizeof handle_types[0])) {
        return CONTRACT_TYPE_OFF_LIST;
    }
    return text_is(next_meaningful(&after), "*") ? CONTRACT_TYPE_FINE : CONTRACT_TYPE_NOT_POINTER;
}

struct contract_type_verdict contract_type_judge(const struct contract_names *names, struct text type)
{
    struct contract_type_verdict verdict = {CONTRACT_TYPE_FINE, {"", 0}};
    struct type_cursor cursor = {type, 0};
    bool tagged = false;
    for (struct text token = next_token(&cursor); token.length > 0 && verdict.use == CONTRACT_TYPE_FINE; token = next_token(&cursor)) {
        if (is_contract_name(names, token, tagged)) {
            verdict.use = use_of(token, cursor);
            verdict.name = token;
        }
        tagged = is_tag_keyword(token);
    }
    return verdict;
}

static bool is_handle_name(const struct contract_names *names, struct text token, bool tagged)
{
    return is_contract_name(names, token, tagged) && in_list(token, handle_types, sizeof handle_types / sizeof handle_types[0]);
}

struct text contract_type_handle(const struct contract_names *names, struct text type)
{
    struct type_cursor cursor = {type, 0};
    struct text none = {"", 0};
    struct text token = next_meaningful(&cursor);
    bool tagged = is_tag_keyword(token);
    if (tagged) {
        token = next_token(&cursor);
    }
    if (!is_handle_name(names, token, tagged) || !text_is(next_meaningful(&cursor), "*")) {
        return none;
    }
    return next_meaningful(&cursor).length == 0 ? token : none;
}

static bool only_bounds(struct type_cursor *cursor, struct text token)
{
    while (text_is(token, "[")) {
        token = next_token(cursor);
        while (token.length > 0 && !text_is(token, "]")) {
            token = next_token(cursor);
        }
        if (token.length == 0) {
            return false;
        }
        token = next_meaningful(cursor);
    }
    return token.length == 0;
}

enum contract_holding contract_type_holding(const struct contract_names *names, struct text type)
{
    struct type_cursor cursor = {type, 0};
    struct text token = next_meaningful(&cursor);
    bool tagged = is_tag_keyword(token);
    if (tagged) {
        token = next_token(&cursor);
    }
    if (!is_handle_name(names, token, tagged) || !text_is(next_meaningful(&cursor), "*")) {
        return CONTRACT_HOLDS_NONE;
    }
    token = next_meaningful(&cursor);
    if (token.length == 0) {
        return CONTRACT_HOLDS_HANDLE;
    }
    return only_bounds(&cursor, token) ? CONTRACT_HOLDS_ARRAY : CONTRACT_HOLDS_NONE;
}

static bool is_function_pointer(struct type_cursor *cursor)
{
    struct text token = next_meaningful(cursor);
    while (text_is(token, "*")) {
        token = next_meaningful(cursor);
    }
    return text_is(token, ")") && text_is(next_meaningful(cursor), "(");
}

static bool points_on(struct type_cursor *cursor)
{
    struct text token = next_meaningful(cursor);
    if (!text_is(token, "(")) {
        return text_is(token, "*");
    }
    return text_is(next_meaningful(cursor), "*") && !is_function_pointer(cursor);
}

bool contract_type_reaches_handle(const struct contract_names *names, struct text type)
{
    struct type_cursor cursor = {type, 0};
    bool tagged = false;
    for (struct text token = next_token(&cursor); token.length > 0; token = next_token(&cursor)) {
        struct type_cursor after = cursor;
        if (is_handle_name(names, token, tagged) && text_is(next_meaningful(&after), "*") && points_on(&after)) {
            return true;
        }
        tagged = is_tag_keyword(token);
    }
    return false;
}

bool contract_type_mentions_handle(const struct contract_names *names, struct text type)
{
    struct type_cursor cursor = {type, 0};
    bool tagged = false;
    for (struct text token = next_token(&cursor); token.length > 0; token = next_token(&cursor)) {
        if (is_handle_name(names, token, tagged)) {
            return true;
        }
        tagged = is_tag_keyword(token);
    }
    return false;
}

bool contract_type_has_typeof(struct text type)
{
    static const char *const spellings[] = {"typeof", "__typeof", "__typeof__", "typeof_unqual", "__typeof_unqual", "__typeof_unqual__"};
    struct type_cursor cursor = {type, 0};
    for (struct text token = next_token(&cursor); token.length > 0; token = next_token(&cursor)) {
        if (in_list(token, spellings, sizeof spellings / sizeof spellings[0])) {
            return true;
        }
    }
    return false;
}

struct text contract_code_name(const struct contract_names *names, struct text code)
{
    struct type_cursor cursor = {code, 0};
    for (struct text token = next_token(&cursor); token.length > 0; token = next_token(&cursor)) {
        if (is_contract_name(names, token, false) || is_contract_name(names, token, true)) {
            return token;
        }
    }
    return (struct text){"", 0};
}

bool contract_type_is_open(const struct contract_names *names, struct text type)
{
    struct type_cursor cursor = {type, 0};
    bool tagged = false;
    for (struct text token = next_token(&cursor); token.length > 0; token = next_token(&cursor)) {
        if (is_contract_name(names, token, tagged) && in_list(token, free_types, sizeof free_types / sizeof free_types[0])) {
            return true;
        }
        tagged = is_tag_keyword(token);
    }
    return false;
}
