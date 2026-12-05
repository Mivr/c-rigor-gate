#include "toml_document.h"

#include "buffer.h"

bool toml_document_parse(struct pyaccess access, struct toml_input input, struct text where, struct json_value **document)
{
    struct failure inner;
    failure_clear(&inner);
    if (toml_parse_command(access.arena, input, document, &inner)) {
        return true;
    }
    if (!failure_is_value_error(&inner)) {
        return pyaccess_raise(access, inner.kind, inner.message);
    }
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_text(&message, where);
    buffer_add_string(&message, " is not valid TOML: ");
    buffer_add_text(&message, inner.message);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}
