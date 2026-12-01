#include "failure.h"

#include <string.h>

void failure_clear(struct failure *failure)
{
    failure->raised = false;
    failure->kind = "";
    failure->message = text_of("");
}

bool failure_raise(struct failure *failure, const char *kind, struct text message)
{
    if (!failure->raised) {
        failure->raised = true;
        failure->kind = kind;
        failure->message = message;
    }
    return false;
}

bool failure_is_value_error(const struct failure *failure)
{
    static const char *const value_errors[] = {"ValueError", "TOMLDecodeError", "JSONDecodeError", "UnicodeDecodeError"};
    for (size_t i = 0; i < sizeof value_errors / sizeof value_errors[0]; i++) {
        if (strcmp(failure->kind, value_errors[i]) == 0) {
            return true;
        }
    }
    return false;
}
