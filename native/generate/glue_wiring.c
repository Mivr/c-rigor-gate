#include "glue_wiring.h"

#include "glue_catalogs.h"
#include "glue_words.h"

enum { MAX_MOST = 65535 };

static bool open_name(struct text spec, struct text *name)
{
    if (spec.length < 2 || spec.bytes[0] != '*') {
        return false;
    }
    *name = (struct text){spec.bytes + 1, spec.length - 1};
    return true;
}

static const struct glue_slot *find_slot(const struct glue_module *module, struct text name, bool open, size_t *index)
{
    const struct glue_slot *slots = module->slots.items;
    for (size_t i = 0; i < module->slots.count; i++) {
        bool same = open ? slots[i].entry == NULL && text_equal(slots[i].name, name)
                         : slots[i].entry != NULL && text_equal(slots[i].entry->name, name);
        if (same) {
            *index = i;
            return &slots[i];
        }
    }
    return NULL;
}

bool glue_wiring_slot(struct glue_module *module, struct text spec)
{
    struct glue_slot slot = {0};
    size_t index = 0;
    if (open_name(spec, &slot.name)) {
        if (!glue_is_word(slot.name)) {
            return glue_refuse(module, "open slot", spec, "is not '*' and a word of [a-z][a-z0-9_]*");
        }
    } else if ((slot.entry = glue_catalogs_find(module, spec)) == NULL) {
        return glue_refuse(module, "slot", spec, "is no entry of the catalog scans");
    }
    if (find_slot(module, slot.entry == NULL ? slot.name : spec, slot.entry == NULL, &index) != NULL) {
        return glue_refuse(module, "slot", spec, "is listed twice");
    }
    slot.name = slot.entry == NULL ? slot.name : glue_entry_word(module, slot.entry);
    struct glue_slot *added = list_add(module->work.arena, &module->slots, sizeof *added);
    *added = slot;
    return true;
}

bool glue_wiring_entry_use(const struct glue_module *module, struct text name, struct glue_use *use)
{
    *use = (struct glue_use){.entry = glue_catalogs_find(module, name)};
    if (use->entry == NULL) {
        return glue_refuse(module, "entry", name, "is no entry of the catalog scans");
    }
    use->slot = find_slot(module, name, false, &use->slot_index);
    if (use->slot == NULL && !use->entry->has_kind) {
        return glue_refuse(module, "entry", name, "has no kind here (a library entry): list it as a slot");
    }
    return true;
}

bool glue_wiring_use(const struct glue_module *module, struct text name, struct glue_use *use)
{
    struct text open = {0};
    if (!open_name(name, &open)) {
        return glue_wiring_entry_use(module, name, use);
    }
    *use = (struct glue_use){0};
    use->slot = find_slot(module, open, true, &use->slot_index);
    return use->slot != NULL || glue_refuse(module, "open slot", name, "is not in the slot list");
}

static bool same_use(const struct glue_use *left, const struct glue_use *right)
{
    return left->entry == right->entry && left->slot == right->slot;
}

static bool add_emit(struct glue_module *module, struct glue_handler *handler, struct text spec)
{
    size_t colon = spec.length;
    while (colon > 0 && spec.bytes[colon - 1] != ':') {
        colon--;
    }
    struct glue_emit emit = {0};
    struct text digits = {spec.bytes + colon, spec.length - colon};
    if (colon < 2 || !glue_parse_count(digits, &emit.most) || emit.most > MAX_MOST) {
        return glue_refuse(module, "emit", spec, "is not ENTRY:MOST with MOST from 1 to 65535");
    }
    if (!glue_wiring_use(module, (struct text){spec.bytes, colon - 1}, &emit.use)) {
        return false;
    }
    const struct glue_emit *emits = handler->emits.items;
    for (size_t i = 0; i < handler->emits.count; i++) {
        if (same_use(&emits[i].use, &emit.use)) {
            return glue_refuse(module, "emit", spec, "is listed twice for one handler");
        }
    }
    *(struct glue_emit *)list_add(module->work.arena, &handler->emits, sizeof emit) = emit;
    return true;
}

static bool handled_before(const struct glue_module *module, const struct glue_use *use)
{
    const struct glue_handler *handlers = module->handlers.items;
    for (size_t i = 0; i < module->handlers.count; i++) {
        if (same_use(&handlers[i].use, use)) {
            return true;
        }
    }
    return false;
}

bool glue_wiring_handle(struct glue_module *module, struct text spec)
{
    struct list words = {0};
    struct glue_handler handler = {0};
    if (!glue_split(module, spec, &words) || !glue_wiring_entry_use(module, list_text(&words, 0), &handler.use)) {
        return false;
    }
    if (handled_before(module, &handler.use)) {
        return glue_refuse(module, "entry", list_text(&words, 0), "is handled twice");
    }
    for (size_t i = 1; i < words.count; i++) {
        if (!add_emit(module, &handler, list_text(&words, i))) {
            return false;
        }
    }
    *(struct glue_handler *)list_add(module->work.arena, &module->handlers, sizeof handler) = handler;
    return true;
}
