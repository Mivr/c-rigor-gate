#include "product_cell.h"

#include "buffer.h"
#include "pyrepr.h"
#include "regex.h"

static const char *const reserved[] = {"project", "gate", "toolchains", "prelude", "none", "config", "ovr_config", "fbcode",
                                       "fbsource", "fbcode_macros", "buck", "grade", "cache"};

static bool is_reserved(struct text name)
{
    for (size_t i = 0; i < sizeof reserved / sizeof reserved[0]; i++) {
        if (text_is(name, reserved[i])) {
            return true;
        }
    }
    return false;
}

bool product_cell_checked(struct judge_context *context, const struct json_value *name, struct text *cell)
{
    struct regex pattern;
    if (!regex_compile(context->arena, "[a-z][a-z0-9_]{0,31}", &pattern)) {
        return false;
    }
    if (name->kind == JSON_STRING && regex_fullmatch(&pattern, name->string) && !is_reserved(name->string)) {
        *cell = name->string;
        return true;
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "not a product cell name: ");
    pyrepr_value(&message, name);
    buffer_add_string(&message, " (a lower-case identifier, not one of ");
    for (size_t i = 0; i < sizeof reserved / sizeof reserved[0]; i++) {
        buffer_add_string(&message, i == 0 ? "" : ", ");
        buffer_add_string(&message, reserved[i]);
    }
    buffer_add_string(&message, ")");
    return judge_internal_error(context, buffer_text(&message));
}
