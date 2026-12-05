#include "contract_task.h"

#include "buffer.h"
#include "pyrepr.h"
#include "text_set.h"

static const char *const known_keys[] = {"id", "allowed", "protected", "max_files", "role"};
static const char *const roles[] = {"implementer", "test-author", "audit"};

struct loader {
    struct arena *arena;
    const struct json_value *table;
    struct failure *failure;
};

static bool raise_internal(struct failure *failure, struct text message)
{
    return failure_raise(failure, "InternalError", message);
}

static bool is_known(struct text key)
{
    for (size_t i = 0; i < sizeof known_keys / sizeof known_keys[0]; i++) {
        if (text_is(key, known_keys[i])) {
            return true;
        }
    }
    return false;
}

static bool check_unknown_keys(struct arena *arena, const struct json_value *table, struct failure *failure)
{
    struct text *unknown = arena_allocate(arena, (table->count + 1) * sizeof *unknown);
    size_t count = 0;
    for (size_t i = 0; i < table->count; i++) {
        unknown[count] = table->members[i].key;
        count += is_known(table->members[i].key) ? 0 : 1;
    }
    if (count == 0) {
        return true;
    }
    text_sort(unknown, count);
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "unknown contract keys: ");
    for (size_t i = 0; i < count; i++) {
        buffer_add_string(&message, i > 0 ? ", " : "");
        buffer_add_text(&message, unknown[i]);
    }
    return raise_internal(failure, buffer_text(&message));
}

static bool refuse_key(const struct loader *loader, const char *before, const char *key, const char *after)
{
    struct buffer message;
    buffer_start(&message, loader->arena);
    buffer_add_string(&message, before);
    pyrepr_text(&message, text_of(key));
    buffer_add_string(&message, after);
    return raise_internal(loader->failure, buffer_text(&message));
}

static bool compile_list(const struct loader *loader, const char *key, bool required, struct glob_list *list)
{
    const struct json_value *value = json_get_literal(loader->table, key);
    list->count = 0;
    list->globs = NULL;
    if (value == NULL) {
        return !required || refuse_key(loader, "contract is missing key ", key, "");
    }
    if (!json_is_string_list(value)) {
        return refuse_key(loader, "contract key ", key, " must be a list of strings");
    }
    list->globs = arena_allocate(loader->arena, (value->count + 1) * sizeof *list->globs);
    for (list->count = 0; list->count < value->count; list->count++) {
        if (!glob_compile(loader->arena, value->items[list->count]->string, &list->globs[list->count], loader->failure)) {
            return false;
        }
    }
    return true;
}

static bool is_non_negative_integer(const struct json_value *value)
{
    if (value->kind != JSON_INTEGER) {
        return false;
    }
    return value->digits.length > 0 ? value->digits.bytes[0] != '-' : value->integer >= 0;
}

static bool read_max_files(const struct loader *loader, struct contract_task *task)
{
    task->max_files = json_get_literal(loader->table, "max_files");
    if (task->max_files == NULL || is_non_negative_integer(task->max_files)) {
        return true;
    }
    return raise_internal(loader->failure, text_of("contract key 'max_files' must be a non-negative integer"));
}

static bool read_role(const struct loader *loader, struct contract_task *task)
{
    const struct json_value *value = json_get_literal(loader->table, "role");
    task->role = text_of(roles[0]);
    if (value == NULL) {
        return true;
    }
    for (size_t i = 0; value->kind == JSON_STRING && i < sizeof roles / sizeof roles[0]; i++) {
        if (text_is(value->string, roles[i])) {
            task->role = value->string;
            return true;
        }
    }
    return raise_internal(loader->failure, text_of("contract key 'role' must be one of implementer, test-author, audit"));
}

bool contract_task_load(struct arena *arena, const struct json_value *table, struct contract_task *task,
                        struct failure *failure)
{
    struct loader loader = {arena, table, failure};
    if (!check_unknown_keys(arena, table, failure)) {
        return false;
    }
    const struct json_value *contract_id = json_get_literal(table, "id");
    if (contract_id == NULL || contract_id->kind != JSON_STRING || contract_id->string.length == 0) {
        return raise_internal(failure, text_of("contract key 'id' must be a non-empty string"));
    }
    task->contract_id = contract_id->string;
    return compile_list(&loader, "allowed", true, &task->allowed) &&
           compile_list(&loader, "protected", false, &task->protected_globs) && read_max_files(&loader, task) &&
           read_role(&loader, task);
}
