#include "policy_tables.h"

#include "buffer.h"
#include "grade_policy.h"
#include "pyrepr.h"
#include "regex.h"

#include <stdlib.h>

bool policy_tables_read(struct judge_context *context, const struct json_value *document, struct policy_tables *tables)
{
    if (!grade_policy_module_tables(context, document, &tables->object)) {
        return false;
    }
    tables->count = tables->object->count;
    tables->sorted = json_sorted_members(context->arena, tables->object);
    return true;
}

bool policy_tables_check_labels(struct judge_context *context, const struct policy_tables *tables)
{
    struct regex label;
    regex_compile(context->arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &label);
    for (size_t i = 0; i < tables->count; i++) {
        struct text key = tables->object->members[i].key;
        if (!regex_fullmatch(&label, key)) {
            struct buffer message;
            buffer_start(&message, context->arena);
            buffer_add_string(&message, "policy: bad module label ");
            pyrepr_text(&message, key);
            return judge_internal_error(context, buffer_text(&message));
        }
    }
    return true;
}

const struct json_value *policy_tables_find(const struct policy_tables *tables, struct text label)
{
    struct json_member key = {label, NULL};
    const struct json_member *found = tables->count == 0 ? NULL : bsearch(&key, tables->sorted, tables->count, sizeof key, json_member_compare);
    return found == NULL ? NULL : found->value;
}

void policy_tables_obsolete(struct judge_context *context, const struct policy_tables *tables)
{
    for (size_t i = 0; i < tables->count; i++) {
        const struct json_value *level = json_get_literal(tables->sorted[i].value, "level");
        if (level == NULL) {
            continue;
        }
        struct json_value *finding = judge_finding(context, "level-key-obsolete", SEVERITY_ERROR);
        struct buffer value;
        buffer_start(&value, context->arena);
        pyrepr_value(&value, level);
        json_put_literal(context->arena, finding, "module", json_string(context->arena, tables->sorted[i].key));
        json_put_literal(context->arena, finding, "value", json_string(context->arena, buffer_text(&value)));
    }
}
