#include "events.h"

#include "buffer.h"

#include <string.h>

static const long long count_ceiling = 1LL << 32;

void *events_zeroed(struct arena *arena, size_t count, size_t size)
{
    void *start = arena_allocate(arena, (count + 1) * size);
    memset(start, 0, (count + 1) * size);
    return start;
}

bool events_refuse(struct judge_context *context, const char *what, const char *why)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "events: ");
    buffer_add_string(&message, what);
    buffer_add_string(&message, " ");
    buffer_add_string(&message, why);
    return judge_internal_error(context, buffer_text(&message));
}

static const struct json_value *member(const struct json_value *object, const char *key)
{
    if (object == NULL || object->kind != JSON_OBJECT) {
        return NULL;
    }
    return json_get_literal(object, key);
}

static bool refuse_key(struct events_reader reader, const char *key, const char *why)
{
    struct buffer message;
    buffer_start(&message, reader.context->arena);
    buffer_add_string(&message, key);
    buffer_add_string(&message, " ");
    buffer_add_string(&message, why);
    buffer_add_byte(&message, '\0');
    return events_refuse(reader.context, reader.what, buffer_text(&message).bytes);
}

bool events_shape(struct events_reader reader, const struct json_value *object, size_t keys)
{
    if (object == NULL || object->kind != JSON_OBJECT || object->count != keys) {
        return events_refuse(reader.context, reader.what, "is not an object of exactly the keys its shape names");
    }
    return true;
}

bool events_list(struct events_reader reader, const struct json_value *object, const char *key, const struct json_value **list)
{
    *list = member(object, key);
    return (*list != NULL && (*list)->kind == JSON_ARRAY) || refuse_key(reader, key, "is not a list");
}

bool events_name(struct events_reader reader, const struct json_value *object, const char *key, struct text *name)
{
    const struct json_value *value = member(object, key);
    if (value == NULL || value->kind != JSON_STRING || value->string.length == 0) {
        return refuse_key(reader, key, "is not a name");
    }
    *name = value->string;
    return true;
}

bool events_count(struct events_reader reader, const struct json_value *object, const char *key, unsigned long long *number)
{
    const struct json_value *value = member(object, key);
    if (value == NULL || !json_is_integer(value) || value->integer < 0 || value->integer >= count_ceiling) {
        return refuse_key(reader, key, "is not a number from 0 to 2^32 - 1");
    }
    *number = (unsigned long long)value->integer;
    return true;
}

bool events_kind(struct events_reader reader, const struct json_value *object, const char *key, size_t *kind)
{
    unsigned long long number = 0;
    if (!events_count(reader, object, key, &number)) {
        return false;
    }
    if (number >= EVENTS_KIND_LIMIT) {
        return refuse_key(reader, key, "is not a kind below 65536");
    }
    *kind = (size_t)number;
    return true;
}

static bool read_emit(struct events_reader reader, const struct json_value *row, struct events_emit *emit)
{
    return events_shape(reader, row, 2) && events_kind(reader, row, "kind", &emit->kind) && events_count(reader, row, "most", &emit->most);
}

static bool read_handler(struct events_reader reader, const struct json_value *row, struct events_handler *handler)
{
    const struct json_value *emits = NULL;
    if (!events_shape(reader, row, 2) || !events_kind(reader, row, "kind", &handler->kind) || !events_list(reader, row, "emits", &emits)) {
        return false;
    }
    handler->emit_count = emits->count;
    handler->emits = events_zeroed(reader.context->arena, emits->count, sizeof *handler->emits);
    bool good = true;
    for (size_t index = 0; good && index < emits->count; index++) {
        good = read_emit(reader, emits->items[index], &handler->emits[index]);
    }
    return good;
}

static bool read_fold(struct events_reader reader, const struct json_value *row, size_t *kind)
{
    return events_shape(reader, row, 1) && events_kind(reader, row, "kind", kind);
}

static bool read_selector(struct events_reader reader, const struct json_value *row, struct events_selector *selector)
{
    const struct json_value *folds = NULL;
    if (!events_shape(reader, row, 2) || !events_name(reader, row, "name", &selector->name) || !events_list(reader, row, "folds", &folds)) {
        return false;
    }
    selector->fold_count = folds->count;
    selector->folds = events_zeroed(reader.context->arena, folds->count, sizeof *selector->folds);
    bool good = true;
    for (size_t index = 0; good && index < folds->count; index++) {
        good = read_fold(reader, folds->items[index], &selector->folds[index]);
    }
    return good;
}

static bool read_slot(struct events_reader reader, const struct json_value *value, struct text *slot)
{
    if (value->kind == JSON_NULL) {
        slot->bytes = NULL;
        slot->length = 0;
        return true;
    }
    if (value->kind != JSON_STRING || value->string.length == 0) {
        return events_refuse(reader.context, reader.what, "has a slot that is neither an entry name nor null");
    }
    *slot = value->string;
    return true;
}

static bool read_read(struct events_reader reader, const struct json_value *row, struct text *selector)
{
    return events_shape(reader, row, 1) && events_name(reader, row, "selector", selector);
}

static bool read_handlers(struct events_reader reader, const struct json_value *object, struct events_module *module)
{
    const struct json_value *list = NULL;
    bool good = events_list(reader, object, "handlers", &list);
    module->handler_count = good ? list->count : 0;
    module->handlers = events_zeroed(reader.context->arena, module->handler_count, sizeof *module->handlers);
    for (size_t index = 0; good && index < module->handler_count; index++) {
        good = read_handler(reader, list->items[index], &module->handlers[index]);
    }
    return good;
}

static bool read_selectors(struct events_reader reader, const struct json_value *object, struct events_module *module)
{
    const struct json_value *list = NULL;
    bool good = events_list(reader, object, "selectors", &list);
    module->selector_count = good ? list->count : 0;
    module->selectors = events_zeroed(reader.context->arena, module->selector_count, sizeof *module->selectors);
    for (size_t index = 0; good && index < module->selector_count; index++) {
        good = read_selector(reader, list->items[index], &module->selectors[index]);
    }
    return good;
}

static bool read_reads(struct events_reader reader, const struct json_value *object, struct events_module *module)
{
    const struct json_value *list = NULL;
    bool good = events_list(reader, object, "reads", &list);
    module->read_count = good ? list->count : 0;
    module->reads = events_zeroed(reader.context->arena, module->read_count, sizeof *module->reads);
    for (size_t index = 0; good && index < module->read_count; index++) {
        good = read_read(reader, list->items[index], &module->reads[index]);
    }
    return good;
}

static bool read_slots(struct events_reader reader, const struct json_value *object, struct events_module *module)
{
    const struct json_value *list = NULL;
    bool good = events_list(reader, object, "slots", &list);
    module->slot_count = good ? list->count : 0;
    module->slots = events_zeroed(reader.context->arena, module->slot_count, sizeof *module->slots);
    for (size_t index = 0; good && index < module->slot_count; index++) {
        good = read_slot(reader, list->items[index], &module->slots[index]);
    }
    return good;
}

static bool read_module(struct judge_context *context, const struct json_value *object, struct events_module *module)
{
    struct events_reader reader = {context, "a module"};
    return events_shape(reader, object, 6) && events_name(reader, object, "object", &module->object) &&
           events_name(reader, object, "name", &module->name) &&
           read_handlers(reader, object, module) && read_selectors(reader, object, module) && read_reads(reader, object, module) &&
           read_slots(reader, object, module);
}

bool events_read_modules(struct judge_context *context, const struct json_value *list, struct events_document *document)
{
    document->module_count = list->count;
    document->modules = events_zeroed(context->arena, list->count, sizeof *document->modules);
    bool good = true;
    for (size_t index = 0; good && index < list->count; index++) {
        good = read_module(context, list->items[index], &document->modules[index]);
    }
    return good;
}
