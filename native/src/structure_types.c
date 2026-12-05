#include "structure_types.h"

#include "pycheck.h"
#include "utf8.h"

static const char *const integer_names[] = {"char", "signed_char", "unsigned_char", "short", "unsigned_short", "int", "unsigned_int",
                                            "long", "unsigned_long", "long_long", "unsigned_long_long", "_Bool", "enum"};

struct shape {
    bool open;
    bool prototyped;
    bool variadic;
};

struct groups {
    long depth;
    size_t count;
    struct text first;
    size_t body;
};

static bool space_at(struct text type, size_t offset, size_t *length)
{
    *length = 1;
    return utf8_is_python_space(utf8_decode(type, offset, length));
}

static bool next_token(struct text type, size_t *offset, struct text *token)
{
    size_t length = 1;
    while (*offset < type.length && space_at(type, *offset, &length)) {
        *offset += length;
    }
    if (*offset >= type.length) {
        return false;
    }
    size_t start = *offset;
    while (*offset < type.length && !space_at(type, *offset, &length)) {
        *offset += length;
    }
    token->bytes = type.bytes + start;
    token->length = *offset - start;
    return true;
}

static void read_body(struct groups *groups, struct text token)
{
    groups->body++;
    if (groups->depth == 0 && text_is(token, ",")) {
        groups->count = 0;
        return;
    }
    groups->depth += text_is(token, "(") ? 1 : text_is(token, ")") ? -1 : 0;
    groups->first = groups->count == 0 ? token : groups->first;
    groups->count++;
}

static struct shape shape_of(struct text type)
{
    struct shape shape = {false, false, false};
    struct groups groups = {0, 0, {"", 0}, 0};
    struct text token;
    struct text pending = {"", 0};
    bool held = false;
    size_t offset = 0;
    while (next_token(type, &offset, &token)) {
        if (held) {
            read_body(&groups, pending);
        }
        held = shape.open;
        pending = token;
        shape.open = shape.open || text_is(token, "(");
    }
    shape.prototyped = groups.body > 0;
    shape.variadic = groups.body > 0 && groups.count == 1 && text_is(groups.first, "...");
    return shape;
}

static bool refuse(struct structure_model *model)
{
    return failure_raise(model->context->failure, "ValueError", text_of("'(' is not in list"));
}

bool structure_type_variadic(struct structure_model *model, struct text type, bool *variadic)
{
    struct shape shape = shape_of(type);
    *variadic = shape.variadic;
    return shape.open || refuse(model);
}

bool structure_type_wild(struct structure_model *model, struct text type, bool *wild)
{
    struct shape shape = shape_of(type);
    *wild = !shape.prototyped || shape.variadic;
    return shape.open || refuse(model);
}

static bool same_token(struct text left, struct text right)
{
    struct name_list integers = {integer_names, 13};
    if (text_equal(left, right)) {
        return true;
    }
    return (text_is(left, "enum") && pycheck_name_in(right, integers)) || (text_is(right, "enum") && pycheck_name_in(left, integers));
}

static bool same_tokens(struct text left, struct text right)
{
    size_t left_offset = 0;
    size_t right_offset = 0;
    struct text left_token;
    struct text right_token;
    while (true) {
        bool left_more = next_token(left, &left_offset, &left_token);
        bool right_more = next_token(right, &right_offset, &right_token);
        if (!left_more || !right_more) {
            return left_more == right_more;
        }
        if (!same_token(left_token, right_token)) {
            return false;
        }
    }
}

bool structure_type_compatible(struct structure_model *model, const struct text *left, const struct text *right, bool *compatible)
{
    bool wild = false;
    *compatible = true;
    if (left == NULL || right == NULL) {
        return true;
    }
    if (!structure_type_wild(model, *left, &wild)) {
        return false;
    }
    if (!wild && !structure_type_wild(model, *right, &wild)) {
        return false;
    }
    *compatible = wild || same_tokens(*left, *right);
    return true;
}
